package observability

// 对齐 NestJS modules/infra/api_log/api_error.service.ts: 前后端错误观测写 CH mon_error_log

import (
	"context"
	"encoding/base64"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"math"
	"net/http"
	"regexp"
	"strings"
	"sync/atomic"
	"time"

	"github.com/gin-gonic/gin"
	"github.com/go-redis/redis/v8"
	"github.com/google/uuid"

	"server_go/config"
	"server_go/internal/base/rediskey"

	"server_go/pkg/reqtrace"
	"server_go/pkg/response"
)

const errorLogTable = "mon_error_log"
const errorMaxQueryHours = 24 * 90

var (
	frontendEventIDRe = regexp.MustCompile(`^([A-Za-z0-9][A-Za-z0-9:_-]*)?$`)
	errorCursorIDRe   = regexp.MustCompile(`^[A-Za-z0-9:_-]{1,128}$`)
	fingerprintRe     = regexp.MustCompile(`^[0-9a-fA-F]{32}$`)
)

type apiErrorService struct {
	redis  *redis.Client
	buffer *chLogBuffer
	closed atomic.Bool
}

var activeErrors atomic.Pointer[apiErrorService]

func newAPIErrorService(client *redis.Client) *apiErrorService {
	service := &apiErrorService{redis: client, buffer: newCHLogBuffer("APIError", errorLogTable, 5000, 100, 200, 500*time.Millisecond)}
	activeErrors.Store(service)
	return service
}

func (s *apiErrorService) close() {
	s.closed.Store(true)
	activeErrors.CompareAndSwap(s, nil)
	s.buffer.close()
}

func clampCode(value int64, maxValue int64) int64 {
	return int64(math.Min(float64(maxValue), math.Max(0, float64(value))))
}

// recordFromContext 后端错误采集: HTTP >=400(对齐 Nest 异常过滤器)或 HTTP 200 + 业务码 >=400(对齐 ApiAccessLogInterceptor)
func (s *apiErrorService) recordFromContext(c *gin.Context, body []byte, duration time.Duration) {
	defer func() {
		if recovered := recover(); recovered != nil {
			monitorLog.Errorf("[APIError] 采集错误日志失败: %v", recovered)
		}
	}()
	status := c.Writer.Status()
	diagnosticValue, hasDiagnostic := c.Get(response.FailureKey)
	diagnostic, _ := diagnosticValue.(response.FailureDiagnostic)
	var payload struct {
		Code    int    `json:"code"`
		Msg     string `json:"msg"`
		Message string `json:"message"`
	}
	_ = json.Unmarshal(body, &payload)
	businessCode := payload.Code
	message := payload.Msg
	if message == "" {
		message = payload.Message
	}
	stack := ""
	if hasDiagnostic {
		message, stack, businessCode = diagnostic.Message, diagnostic.Stack, diagnostic.BusinessCode
	}
	if status < 400 && businessCode < 400 {
		return
	}
	errorType := "business_error"
	if status >= 400 {
		errorType = "api_error"
	}
	traceID := c.Writer.Header().Get(reqtrace.Header)
	if message == "" {
		message = fmt.Sprintf("HTTP %d", status)
	}
	now := isoNow()
	s.enqueue(map[string]any{
		"event_time": now, "occurred_at": now, "event_id": uuid.NewString(), "business_code": clampCode(int64(businessCode), math.MaxUint32),
		"source": "backend", "app": "", "runtime": "go", "error_type": errorType,
		"message": capText(message, 4000), "stack": capText(stack, 12000),
		"method": capText(c.Request.Method, 16), "path": observabilityPath(c.Request.URL.RequestURI()), "route": capText(c.FullPath(), 256),
		"status_code": clampCode(int64(status), 65535), "duration_ms": clampCode(duration.Milliseconds(), math.MaxUint32),
		"trace_id": capText(traceID, 128), "client_request_id": capText(c.GetHeader("X-Client-Request-Id"), 128),
		"release": capText(config.C.App.AppRelease, 128), "session_id": "",
		"user_agent": capText(c.Request.UserAgent(), 512), "client_ip": capText(c.ClientIP(), 128), "metadata": "",
	})
}

// enqueue 派生 category/fingerprint 后入队(对齐 Nest enqueue)
func (s *apiErrorService) enqueue(row map[string]any) {
	if s.closed.Load() {
		return
	}
	errorType, message := row["error_type"].(string), row["message"].(string)
	status, code := int(row["status_code"].(int64)), int(row["business_code"].(int64))
	row["category"] = observabilityCategory(errorType, status, code, message)
	row["fingerprint"] = observabilityFingerprint(row["source"].(string), errorType, row["method"].(string), row["path"].(string), status, code, message, row["stack"].(string))
	s.buffer.push(row)
}

type frontendErrorEvent struct {
	EventID         *string         `json:"eventId"`
	OccurredAt      *float64        `json:"occurredAt"`
	Type            *string         `json:"type"`
	Message         *string         `json:"message"`
	Stack           *string         `json:"stack"`
	Path            *string         `json:"path"`
	Route           *string         `json:"route"`
	Method          *string         `json:"method"`
	Status          *float64        `json:"status"`
	Code            *float64        `json:"code"`
	DurationMs      *float64        `json:"durationMs"`
	TraceID         *string         `json:"traceId"`
	ClientRequestID *string         `json:"clientRequestId"`
	Release         *string         `json:"release"`
	SessionID       *string         `json:"sessionId"`
	UserAgent       *string         `json:"userAgent"`
	Metadata        json.RawMessage `json:"metadata"`
}

func strValue(value *string) string {
	if value == nil {
		return ""
	}
	return *value
}

func intField(name string, value *float64, maxValue float64) error {
	if value != nil && (*value != math.Trunc(*value) || *value < 0 || *value > maxValue) {
		return badRequest(fmt.Sprintf("events.%s must not be greater than %.0f", name, maxValue))
	}
	return nil
}

// validateFrontendEvent 对齐 FrontendErrorEventDto 校验(外部输入边界)
func validateFrontendEvent(event frontendErrorEvent) error {
	lengths := []struct {
		name  string
		value *string
		limit int
	}{{"eventId", event.EventID, 128}, {"type", event.Type, 64}, {"message", event.Message, 4000}, {"stack", event.Stack, 12000},
		{"path", event.Path, 1024}, {"route", event.Route, 256}, {"method", event.Method, 16}, {"traceId", event.TraceID, 128},
		{"clientRequestId", event.ClientRequestID, 128}, {"release", event.Release, 128}, {"sessionId", event.SessionID, 128}, {"userAgent", event.UserAgent, 512}}
	for _, item := range lengths {
		if item.value != nil && len([]rune(*item.value)) > item.limit {
			return badRequest(fmt.Sprintf("events.%s must be shorter than or equal to %d characters", item.name, item.limit))
		}
	}
	if event.EventID != nil && !frontendEventIDRe.MatchString(*event.EventID) {
		return badRequest("events.eventId must match /^([A-Za-z0-9][A-Za-z0-9:_-]*)?$/ regular expression")
	}
	for _, item := range []struct {
		name     string
		value    *float64
		maxValue float64
	}{{"occurredAt", event.OccurredAt, 4102444800000}, {"status", event.Status, 65535}, {"code", event.Code, 65535}, {"durationMs", event.DurationMs, 4294967295}} {
		if err := intField(item.name, item.value, item.maxValue); err != nil {
			return err
		}
	}
	if len(event.Metadata) > 0 && string(event.Metadata) != "null" {
		trimmed := strings.TrimSpace(string(event.Metadata))
		if !strings.HasPrefix(trimmed, "{") {
			return badRequest("events.metadata must be an object")
		}
		if len(trimmed) > 4000 {
			return badRequest("events.metadata failed boundedErrorMetadata")
		}
	}
	return nil
}

func floatInt(value *float64) int64 {
	if value == nil {
		return 0
	}
	return int64(*value)
}

func (s *apiErrorService) frontendRow(event frontendErrorEvent, c *gin.Context) map[string]any {
	now := time.Now().UTC()
	occurredAt := isoTime(now)
	if event.OccurredAt != nil {
		occurredAt = isoTime(time.UnixMilli(int64(*event.OccurredAt)))
	}
	eventID := strValue(event.EventID)
	if eventID == "" {
		eventID = uuid.NewString()
	}
	errorType := strValue(event.Type)
	if errorType == "" {
		errorType = "runtime_error"
	}
	app, metadata := "", ""
	if len(event.Metadata) > 0 && string(event.Metadata) != "null" {
		var fields map[string]any
		if err := json.Unmarshal(event.Metadata, &fields); err == nil {
			if value, ok := fields["app"].(string); ok && (value == "admin" || value == "client") {
				app = value
			}
		}
		metadata = capText(string(event.Metadata), 4000)
	}
	userAgent := strValue(event.UserAgent)
	if userAgent == "" {
		userAgent = c.Request.UserAgent()
	}
	return map[string]any{
		"event_time": isoTime(now), "occurred_at": occurredAt, "event_id": eventID,
		"business_code": clampCode(floatInt(event.Code), 65535), "source": "frontend", "app": app, "runtime": "browser",
		"error_type": capText(errorType, 64), "message": capText(strValue(event.Message), 4000), "stack": capText(strValue(event.Stack), 12000),
		"method": capText(strValue(event.Method), 16), "path": observabilityPath(strValue(event.Path)), "route": capText(strValue(event.Route), 256),
		"status_code": clampCode(floatInt(event.Status), 65535), "duration_ms": clampCode(floatInt(event.DurationMs), math.MaxUint32),
		"trace_id": capText(strValue(event.TraceID), 128), "client_request_id": capText(strValue(event.ClientRequestID), 128),
		"release": capText(strValue(event.Release), 128), "session_id": capText(strValue(event.SessionID), 128),
		"user_agent": capText(userAgent, 512), "client_ip": capText(c.ClientIP(), 128), "metadata": metadata,
	}
}

// recordFrontendEvents 按事件身份 SET NX 去重(pipeline 一次往返), 去重失败上抛不吞
func (s *apiErrorService) recordFrontendEvents(ctx context.Context, events []frontendErrorEvent, c *gin.Context) (gin.H, error) {
	pipe := s.redis.Pipeline()
	commands := map[int]*redis.BoolCmd{}
	for index, event := range events {
		status := 0
		if event.Status != nil {
			status = int(*event.Status)
		}
		hash := observabilityEventHash(observabilityEvent{EventID: strValue(event.EventID), SessionID: strValue(event.SessionID),
			ClientRequestID: strValue(event.ClientRequestID), Type: strValue(event.Type), Path: strValue(event.Path), Status: status})
		if hash != "" {
			commands[index] = pipe.SetNX(ctx, rediskey.ObservabilityClientEvent(hash), "1", rediskey.ObservabilityRedisKeyTTLClientEvent)
		}
	}
	if len(commands) > 0 {
		if _, err := pipe.Exec(ctx); err != nil {
			return nil, err
		}
	}
	accepted := []string{}
	for index, event := range events {
		command, deduplicated := commands[index]
		if !deduplicated || command.Val() {
			s.enqueue(s.frontendRow(event, c))
		}
		if strValue(event.EventID) != "" {
			accepted = append(accepted, *event.EventID)
		}
	}
	return gin.H{"accepted": len(events), "acceptedEventIds": accepted}, nil
}

type errorListQuery struct {
	Category   string
	App        string
	EndTime    string
	Hours      int64
	Source     string
	Runtime    string
	ErrorType  string
	Path       string
	StatusCode *int64
	Cursor     string
	Sort       string
	Limit      int64
}

func parseErrorListQuery(c *gin.Context) (errorListQuery, error) {
	query := errorListQuery{Category: c.Query("category"), App: c.Query("app"), EndTime: c.Query("endTime"), Source: c.Query("source"),
		Runtime: c.Query("runtime"), ErrorType: c.Query("errorType"), Path: c.Query("path"), Cursor: c.Query("cursor"), Sort: c.DefaultQuery("sort", "time")}
	var ok bool
	if query.Hours, ok = queryInt(c, "hours", 24, 1, errorMaxQueryHours); !ok {
		return query, badRequest("hours must not be greater than 2160")
	}
	if query.Limit, ok = queryInt(c, "limit", 100, 1, 1000); !ok {
		return query, badRequest("limit must not be greater than 1000")
	}
	if c.Query("statusCode") != "" {
		status, valid := queryInt(c, "statusCode", 0, 0, 65535)
		if !valid {
			return query, badRequest("statusCode must not be greater than 65535")
		}
		query.StatusCode = &status
	}
	switch {
	case !oneOf(query.Category, "", "application", "access", "environment", "layout"):
		return query, badRequest("category must be one of the following values: application, access, environment, layout")
	case !oneOf(query.App, "", "admin", "client"):
		return query, badRequest("app must be one of the following values: admin, client")
	case query.EndTime != "" && !accessEndTimeRe.MatchString(query.EndTime):
		return query, badRequest("endTime must be RFC 3339 date")
	case !oneOf(query.Source, "", "frontend", "backend"):
		return query, badRequest("source must be one of the following values: frontend, backend")
	case !oneOf(query.Runtime, "", "browser", "nest", "go", "rust"):
		return query, badRequest("runtime must be one of the following values: browser, nest, go, rust")
	case len(query.ErrorType) > 64:
		return query, badRequest("errorType must be shorter than or equal to 64 characters")
	case len(query.Path) > 256:
		return query, badRequest("path must be shorter than or equal to 256 characters")
	case len(query.Cursor) > 512:
		return query, badRequest("cursor must be shorter than or equal to 512 characters")
	case !oneOf(query.Sort, "time", "duration"):
		return query, badRequest("sort must be one of the following values: time, duration")
	}
	return query, nil
}

func (s *apiErrorService) query(ctx context.Context, query errorListQuery) (gin.H, error) {
	end := time.Now()
	if query.EndTime != "" {
		parsed, err := time.Parse(time.RFC3339Nano, query.EndTime)
		if err != nil {
			return nil, badRequest("查询截止时间无效")
		}
		end = parsed
	}
	now := time.Now()
	if end.After(now.Add(time.Minute)) || end.Before(now.Add(-errorMaxQueryHours*time.Hour)) {
		return nil, badRequest("查询截止时间无效")
	}
	end = end.Truncate(time.Millisecond)
	endTime := isoTime(end)
	conditions := []string{"event_time >= parseDateTime64BestEffort({startTime:String})", "event_time < parseDateTime64BestEffort({endTime:String})"}
	params := map[string]any{"hours": query.Hours, "limit": query.Limit + 1, "startTime": isoTime(end.Add(-time.Duration(query.Hours) * time.Hour)), "endTime": endTime}
	if query.Category != "" {
		conditions = append(conditions, observabilityCategorySQL+" = {category:String}")
		params["category"] = query.Category
	}
	if query.App != "" {
		conditions = append(conditions, "app = {app:String}")
		params["app"] = query.App
	}
	if query.Source != "" {
		conditions = append(conditions, "source = {source:String}")
		params["source"] = capText(query.Source, 32)
	}
	if query.Runtime != "" {
		conditions = append(conditions, "runtime = {runtime:String}")
		params["runtime"] = capText(query.Runtime, 32)
	}
	if query.ErrorType != "" {
		conditions = append(conditions, "error_type = {errorType:String}")
		params["errorType"] = capText(query.ErrorType, 64)
	}
	if query.Path != "" {
		conditions = append(conditions, "positionCaseInsensitiveUTF8(path, {path:String}) > 0")
		params["path"] = query.Path
	}
	if query.StatusCode != nil {
		conditions = append(conditions, "status_code = {statusCode:UInt16}")
		params["statusCode"] = *query.StatusCode
	}
	where := strings.Join(conditions, " AND ")
	rowConditions := append([]string(nil), conditions...)
	if query.Cursor != "" {
		cursor, err := decodeErrorCursor(query.Cursor, query.Sort, end)
		if err != nil {
			return nil, err
		}
		params["cursorTime"] = isoTime(time.UnixMilli(cursor.Timestamp))
		params["cursorId"] = cursor.EventID
		params["cursorDuration"] = cursor.Duration
		if query.Sort == "duration" {
			rowConditions = append(rowConditions, "(duration_ms,event_time,event_id) < ({cursorDuration:UInt32},parseDateTime64BestEffort({cursorTime:String}),{cursorId:String})")
		} else {
			rowConditions = append(rowConditions, "(event_time,event_id) < (parseDateTime64BestEffort({cursorTime:String}),{cursorId:String})")
		}
	}
	order := "event_time DESC,event_id DESC"
	if query.Sort == "duration" {
		order = "duration_ms DESC,event_time DESC,event_id DESC"
	}
	rows, queryErr := storage.query(ctx, `SELECT event_time,toUnixTimestamp64Milli(event_time) AS timestamp,occurred_at,event_id,source,app,runtime,error_type,
		`+observabilityCategorySQL+` AS event_category,
		`+observabilityFingerprintSQL+` AS error_fingerprint,
		message,stack,method,path,route,status_code,business_code,duration_ms,trace_id,client_request_id,release,session_id,user_agent,client_ip,metadata
		FROM `+errorLogTable+` WHERE `+strings.Join(rowConditions, " AND ")+` ORDER BY `+order+` LIMIT {limit:UInt32}`, params)
	if queryErr != nil {
		return nil, queryErr
	}
	totals, queryErr := storage.query(ctx, `SELECT count() AS total,countIf(source='frontend') AS frontend,countIf(source='backend') AS backend,
		uniqExact(`+observabilityFingerprintSQL+`) AS fingerprints FROM `+errorLogTable+` WHERE `+where, params)
	if queryErr != nil {
		return nil, queryErr
	}
	summary, queryErr := storage.query(ctx, `SELECT source,runtime,error_type,status_code,count() AS count,max(event_time) AS last_seen
		FROM `+errorLogTable+` WHERE `+where+` GROUP BY source,runtime,error_type,status_code ORDER BY count DESC LIMIT 100`, params)
	if queryErr != nil {
		return nil, queryErr
	}
	hasNext := int64(len(rows)) > query.Limit
	if hasNext {
		rows = rows[:query.Limit]
	}
	for _, row := range rows {
		row["timestamp"] = toInt64(row["timestamp"])
		row["category"] = row["event_category"]
		row["fingerprint"] = row["error_fingerprint"]
		delete(row, "event_category")
		delete(row, "error_fingerprint")
	}
	nextCursor := ""
	if hasNext && len(rows) > 0 {
		last := rows[len(rows)-1]
		raw, err := json.Marshal(accessCursor{Timestamp: last["timestamp"].(int64), EventID: toText(last["event_id"]), Duration: toInt64(last["duration_ms"]), Sort: query.Sort})
		if err != nil {
			return nil, err
		}
		nextCursor = base64.RawURLEncoding.EncodeToString(raw)
	}
	for _, row := range summary {
		row["count"] = toInt64(row["count"])
	}
	var total, frontend, backend, fingerprints int64
	if len(totals) > 0 {
		total, frontend, backend, fingerprints = toInt64(totals[0]["total"]), toInt64(totals[0]["frontend"]), toInt64(totals[0]["backend"]), toInt64(totals[0]["fingerprints"])
	}
	return gin.H{"hours": query.Hours, "nextCursor": nextCursor, "limit": query.Limit, "endTime": endTime, "total": total, "rows": rows, "summary": summary,
		"counts": gin.H{"frontend": frontend, "backend": backend, "fingerprints": fingerprints}}, nil
}

func decodeErrorCursor(text, sort string, end time.Time) (accessCursor, error) {
	invalid := badRequest("分页游标无效")
	raw, err := base64.RawURLEncoding.DecodeString(strings.TrimRight(text, "="))
	if err != nil {
		return accessCursor{}, invalid
	}
	var cursor accessCursor
	if err := json.Unmarshal(raw, &cursor); err != nil {
		return accessCursor{}, invalid
	}
	if cursor.Timestamp <= 0 || cursor.Timestamp > end.UnixMilli() || !errorCursorIDRe.MatchString(cursor.EventID) || cursor.Sort != sort ||
		cursor.Duration < 0 || cursor.Duration > apiAccessMaxThreshold {
		return accessCursor{}, invalid
	}
	return cursor, nil
}

type errorSelectedEvent struct {
	Timestamp   int64  `json:"timestamp"`
	EventID     string `json:"eventId"`
	Fingerprint string `json:"fingerprint"`
}

func validateErrorRecords(records []errorSelectedEvent) error {
	if len(records) < 1 || len(records) > 1000 {
		return badRequest("records must contain between 1 and 1000 elements")
	}
	for _, record := range records {
		switch {
		case record.Timestamp < 1 || record.Timestamp > 10413791999999:
			return badRequest("records.timestamp must not be greater than 10413791999999")
		case len(record.EventID) > 128:
			return badRequest("records.eventId must be shorter than or equal to 128 characters")
		case !fingerprintRe.MatchString(record.Fingerprint):
			return badRequest("records.fingerprint must match /^[0-9a-fA-F]{32}$/ regular expression")
		}
	}
	return nil
}

func (s *apiErrorService) deleteLogs(ctx context.Context, records []errorSelectedEvent) error {
	start, end := records[0].Timestamp, records[0].Timestamp
	params := map[string]any{}
	tuples := make([]string, 0, len(records))
	for index, record := range records {
		start, end = min(start, record.Timestamp), max(end, record.Timestamp)
		params[fmt.Sprintf("time%d", index)] = isoTime(time.UnixMilli(record.Timestamp))
		params[fmt.Sprintf("id%d", index)] = record.EventID
		params[fmt.Sprintf("fingerprint%d", index)] = record.Fingerprint
		tuples = append(tuples, fmt.Sprintf("(parseDateTime64BestEffort({time%d:String}),{id%d:String},{fingerprint%d:String})", index, index, index))
	}
	params["start"], params["end"] = isoTime(time.UnixMilli(start)), isoTime(time.UnixMilli(end))
	return mutateLogs(ctx, "DELETE FROM "+errorLogTable+" WHERE event_time >= parseDateTime64BestEffort({start:String}) AND event_time <= parseDateTime64BestEffort({end:String}) AND (event_time,event_id,"+
		observabilityFingerprintSQL+") IN ("+strings.Join(tuples, ",")+") SETTINGS lightweight_deletes_sync = 1", params)
}

type apiErrorHandler struct{ service *apiErrorService }

func (h *apiErrorHandler) ingest(c *gin.Context) {
	// Match the dedicated Nest JSON parser limit, including chunked uploads.
	const bodyLimit = 512 << 10
	if c.Request.ContentLength > bodyLimit {
		response.FailStatus(c, http.StatusRequestEntityTooLarge, http.StatusRequestEntityTooLarge, "请求体过大")
		return
	}
	body, err := io.ReadAll(http.MaxBytesReader(c.Writer, c.Request.Body, bodyLimit))
	if err != nil {
		var tooLarge *http.MaxBytesError
		if errors.As(err, &tooLarge) {
			response.FailStatus(c, http.StatusRequestEntityTooLarge, http.StatusRequestEntityTooLarge, "请求体过大")
		} else {
			bindError(c, err)
		}
		return
	}
	var input struct {
		Events []frontendErrorEvent `json:"events"`
	}
	if err := json.Unmarshal(body, &input); err != nil {
		bindError(c, err)
		return
	}
	if input.Events == nil {
		response.FailStatus(c, 400, 400, "events must be an array")
		return
	}
	if len(input.Events) > rediskey.ObservabilityRedisKeyLimitsBatchEvents {
		response.FailStatus(c, 400, 400, fmt.Sprintf("events must contain no more than %d elements", rediskey.ObservabilityRedisKeyLimitsBatchEvents))
		return
	}
	for _, event := range input.Events {
		if err := validateFrontendEvent(event); err != nil {
			respondErr(c, err)
			return
		}
	}
	result, err := h.service.recordFrontendEvents(c.Request.Context(), input.Events, c)
	if err != nil {
		respondErr(c, err)
		return
	}
	c.JSON(http.StatusAccepted, gin.H{"code": 200, "msg": "Ok", "data": result})
}

func (h *apiErrorHandler) list(c *gin.Context) {
	query, err := parseErrorListQuery(c)
	if err != nil {
		respondErr(c, err)
		return
	}
	result, err := h.service.query(c.Request.Context(), query)
	if err != nil {
		respondErr(c, err)
		return
	}
	response.Ok(c, result)
}

func (h *apiErrorHandler) deleteLogs(c *gin.Context) {
	var input struct {
		Records []errorSelectedEvent `json:"records"`
	}
	if err := c.ShouldBindJSON(&input); err != nil {
		bindError(c, err)
		return
	}
	if err := validateErrorRecords(input.Records); err != nil {
		respondErr(c, err)
		return
	}
	writeMutationResult(c, h.service.deleteLogs(c.Request.Context(), input.Records), true)
}

func (h *apiErrorHandler) clearLogs(c *gin.Context) {
	writeMutationResult(c, mutateLogs(c.Request.Context(), "TRUNCATE TABLE "+errorLogTable+" SETTINGS max_table_size_to_drop = 0", nil), false)
}
