package observability

// 对齐 NestJS modules/infra/api_log/api_access.service.ts: 全局访问日志采集(写 CH mon_api_access_log)+ 配置(MySQL mon_api_access_config)

import (
	"bytes"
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
	"gorm.io/gorm"

	"server_go/config"
	"server_go/internal/base/middleware"
	"server_go/internal/base/rediskey"

	"server_go/pkg/reqtrace"
	"server_go/pkg/response"
	"server_go/pkg/utils"
)

const accessLogTable = "mon_api_access_log"
const accessRetentionHours = 2160

// accessBodyPeekLimit 访问日志读取请求体上限; 超限不解析(只记 params/query), 防大包占内存
const accessBodyPeekLimit = 1 << 20

var accessEndTimeRe = regexp.MustCompile(`^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(?:\.\d{1,9})?(?:Z|[+-]\d{2}:\d{2})$`)
var accessCursorTextRe = regexp.MustCompile(`^[A-Za-z0-9_-]+$`)

type apiAccessService struct {
	db       *gorm.DB
	redis    *redis.Client
	workerID string
	policy   atomic.Pointer[apiAccessPolicy]
	version  atomic.Int64
	buffer   *chLogBuffer
	closed   atomic.Bool
	cancel   context.CancelFunc
	done     chan struct{}
}

var activeAccess atomic.Pointer[apiAccessService]

func newAPIAccessService(db *gorm.DB, client *redis.Client, workerID string) *apiAccessService {
	service := &apiAccessService{db: db, redis: client, workerID: workerID, done: make(chan struct{}),
		buffer: newCHLogBuffer("APIAccess", accessLogTable, 5000, 200, 200, time.Second)}
	policy, err := buildAPIAccessPolicy(defaultAPIAccessConfig(config.C.App.APIAccessLogEnable))
	if err != nil {
		panic(err)
	}
	service.policy.Store(policy)
	if _, err := service.loadConfig(context.Background()); err != nil {
		monitorLog.Errorf("[APIAccess] 配置加载失败: %+v", err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	service.cancel = cancel
	go service.watchConfig(ctx)
	activeAccess.Store(service)
	return service
}

// loadConfig 读库刷新; 期间有保存则丢弃本次读取结果(对齐 Nest configVersion 防旧值覆盖)
func (s *apiAccessService) loadConfig(ctx context.Context) (apiAccessConfig, error) {
	ctx, cancel := context.WithTimeout(ctx, 5*time.Second)
	defer cancel()
	version := s.version.Load()
	var rows []struct {
		Value string `gorm:"column:value"`
	}
	if err := s.db.WithContext(ctx).Raw("SELECT value FROM mon_api_access_config WHERE id = 1 LIMIT 1").Scan(&rows).Error; err != nil {
		return apiAccessConfig{}, err
	}
	cfg := defaultAPIAccessConfig(config.C.App.APIAccessLogEnable)
	if len(rows) > 0 {
		var stored apiAccessConfig
		if err := json.Unmarshal([]byte(rows[0].Value), &stored); err != nil {
			return apiAccessConfig{}, fmt.Errorf("解析 API 访问配置: %w", err)
		}
		cfg = stored
	}
	policy, err := buildAPIAccessPolicy(cfg)
	if err != nil {
		return apiAccessConfig{}, err
	}
	if version != s.version.Load() {
		return s.policy.Load().Config, nil
	}
	s.policy.Store(policy)
	return policy.Config, nil
}

func (s *apiAccessService) watchConfig(ctx context.Context) {
	defer close(s.done)
	subscription := s.redis.Subscribe(ctx, rediskey.APIAccessConfigChannel)
	defer subscription.Close()
	messages := subscription.Channel()
	refresh := time.NewTicker(10 * time.Second)
	defer refresh.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case <-refresh.C:
			if _, err := s.loadConfig(ctx); err != nil {
				monitorLog.Errorf("[APIAccess] 配置刷新失败: %+v", err)
			}
		case message, ok := <-messages:
			if !ok {
				return
			}
			var event struct {
				Entity string `json:"entity"`
				Action string `json:"action"`
			}
			if err := json.Unmarshal([]byte(message.Payload), &event); err != nil {
				monitorLog.Errorf("[APIAccess] 配置广播解析失败: %+v", err)
				continue
			}
			if event.Entity == "api_access_config" && event.Action == "reload" {
				if _, err := s.loadConfig(ctx); err != nil {
					monitorLog.Errorf("[APIAccess] 配置广播刷新失败: %+v", err)
				}
			}
		}
	}
}

func (s *apiAccessService) saveConfig(ctx context.Context, input apiAccessConfig) (apiAccessConfig, error) {
	policy, err := buildAPIAccessPolicy(input)
	if err != nil {
		return apiAccessConfig{}, badRequest(err.Error())
	}
	serialized, err := json.Marshal(policy.Config)
	if err != nil {
		return apiAccessConfig{}, err
	}
	if len(serialized) > 65535 {
		return apiAccessConfig{}, badRequest("豁免规则内容过长,请减少规则")
	}
	now := time.Now().UTC()
	// 对齐 TypeORM upsert(['id']): 冲突时覆盖 value/create_time/update_time
	if err := s.db.WithContext(ctx).Exec("INSERT INTO mon_api_access_config (id, value, create_time, update_time) VALUES (1, ?, ?, ?) "+
		"ON DUPLICATE KEY UPDATE value = VALUES(value), create_time = VALUES(create_time), update_time = VALUES(update_time)",
		string(serialized), now, now).Error; err != nil {
		return apiAccessConfig{}, err
	}
	s.version.Add(1)
	s.policy.Store(policy)
	if err := s.redis.Publish(ctx, rediskey.APIAccessConfigChannel, `{"entity":"api_access_config","action":"reload"}`).Err(); err != nil {
		return apiAccessConfig{}, err
	}
	return policy.Config, nil
}

func (s *apiAccessService) close() {
	s.closed.Store(true)
	s.cancel()
	<-s.done
	s.buffer.close()
}

// AccessLogMiddleware 全局访问日志 + 错误观测采集; 须在 gin.Engine 上最早挂载(早于 CORS/限流/鉴权),
// 才能覆盖 404、守卫拒绝、限流与 panic(对齐 Nest main.ts 在 requestTrace 之后立即 app.use)
func AccessLogMiddleware() gin.HandlerFunc {
	return func(c *gin.Context) {
		access := activeAccess.Load()
		errorsSvc := activeErrors.Load()
		if access == nil && errorsSvc == nil {
			c.Next()
			return
		}
		start := time.Now()
		var body any
		hasBody := false
		if access != nil && !access.closed.Load() && access.policy.Load().Config.Enabled {
			body, hasBody = peekJSONBody(c)
		}
		writer := &failureCaptureWriter{ResponseWriter: c.Writer}
		c.Writer = writer
		c.Next()
		duration := time.Since(start)
		if errorsSvc != nil {
			errorsSvc.recordFromContext(c, writer.body.Bytes(), duration)
		}
		if access != nil {
			access.record(c, duration, body, hasBody)
		}
	}
}

// failureCaptureWriter 仅在 >=400 时截留前 4KB 响应体, 供错误观测取 msg
type failureCaptureWriter struct {
	gin.ResponseWriter
	body bytes.Buffer
}

func (w *failureCaptureWriter) capture(data []byte) {
	if w.body.Len() < 4096 {
		w.body.Write(data[:min(len(data), 4096-w.body.Len())])
	}
}

func (w *failureCaptureWriter) Write(data []byte) (int, error) {
	w.capture(data)
	return w.ResponseWriter.Write(data)
}

func (w *failureCaptureWriter) WriteString(data string) (int, error) {
	w.capture([]byte(data))
	return w.ResponseWriter.WriteString(data)
}

func (w *failureCaptureWriter) Unwrap() http.ResponseWriter { return w.ResponseWriter }

// peekJSONBody 读取 JSON/表单请求体并原样回填; 非 JSON 或超限不解析
func peekJSONBody(c *gin.Context) (any, bool) {
	if c.Request.Body == nil || c.Request.Body == http.NoBody {
		return nil, false
	}
	contentType := strings.ToLower(c.GetHeader("Content-Type"))
	if !strings.Contains(contentType, "json") {
		return nil, false
	}
	peek, err := io.ReadAll(io.LimitReader(c.Request.Body, accessBodyPeekLimit+1))
	c.Request.Body = io.NopCloser(io.MultiReader(bytes.NewReader(peek), c.Request.Body))
	if err != nil || len(peek) == 0 || len(peek) > accessBodyPeekLimit {
		return nil, false
	}
	var body any
	if err := json.Unmarshal(peek, &body); err != nil {
		return nil, false
	}
	return body, true
}

func (s *apiAccessService) isAPIPath(path string) bool {
	prefix := "/" + strings.Trim(config.C.App.APIPrefix, "/")
	return prefix == "/" || path == prefix || strings.HasPrefix(path, prefix+"/")
}

func scrubJSONValue(value any) any {
	raw, err := json.Marshal(value)
	if err != nil {
		return value
	}
	var scrubbed any
	if err := json.Unmarshal(utils.ScrubSensitiveJSON(raw), &scrubbed); err != nil {
		return value
	}
	return scrubbed
}

func queryObject(c *gin.Context) map[string]any {
	query := map[string]any{}
	for key, values := range c.Request.URL.Query() {
		if len(values) == 1 {
			query[key] = values[0]
		} else {
			query[key] = values
		}
	}
	return query
}

func (s *apiAccessService) requestParams(c *gin.Context, body any, hasBody bool) string {
	params := map[string]any{}
	for _, param := range c.Params {
		params[param.Key] = param.Value
	}
	payload := map[string]any{"params": scrubJSONValue(params), "query": scrubJSONValue(queryObject(c))}
	if hasBody {
		payload["body"] = scrubJSONValue(body)
	}
	raw, err := json.Marshal(payload)
	if err != nil {
		return ""
	}
	return capText(string(raw), 60000)
}

func (s *apiAccessService) record(c *gin.Context, duration time.Duration, body any, hasBody bool) {
	defer func() {
		if recovered := recover(); recovered != nil {
			monitorLog.Errorf("[APIAccess] 采集访问日志失败: %v", recovered)
		}
	}()
	if s.closed.Load() {
		return
	}
	policy := s.policy.Load()
	if !policy.Config.Enabled || !s.isAPIPath(c.Request.URL.Path) {
		return
	}
	prefix := config.C.App.APIPrefix
	path := apiAccessPath(c.Request.URL.Path, prefix)
	route := path
	if c.FullPath() != "" {
		route = apiAccessMatchedRoute(apiAccessPath(c.FullPath(), prefix))
	}
	durationMs := min(duration.Milliseconds(), int64(math.MaxUint32))
	stream := strings.HasPrefix(c.Writer.Header().Get("Content-Type"), "text/event-stream") || c.Writer.Status() == http.StatusSwitchingProtocols
	slow, exemption := policy.classify(c.Request.Method, path, route, durationMs, stream)
	traceID := c.Writer.Header().Get(reqtrace.Header)
	aborted := 0
	if c.Request.Context().Err() != nil {
		aborted = 1
	}
	isSlow := 0
	if slow {
		isSlow = 1
	}
	s.buffer.push(map[string]any{
		"event_time": isoNow(), "request_params": s.requestParams(c, body, hasBody), "user_id": middleware.GetUserID(c),
		"event_id": uuid.NewString(), "runtime": "go", "worker_id": s.workerID,
		"method": capText(c.Request.Method, 16), "path": path, "route": route,
		"query":       capText(utils.ScrubQueryString(c.Request.URL.RawQuery), 2048),
		"status_code": c.Writer.Status(), "duration_ms": durationMs, "threshold_ms": policy.Config.ThresholdMs,
		"is_slow": isSlow, "exemption": exemption, "aborted": aborted,
		"client_ip": capText(c.ClientIP(), 128), "user_agent": capText(c.Request.UserAgent(), 512),
		"trace_id": capText(traceID, 128), "client_request_id": capText(c.GetHeader("X-Client-Request-Id"), 128),
	})
}

type accessListQuery struct {
	Hours       int64
	PageSize    int64
	Path        string
	Method      string
	Runtime     string
	State       string
	StatusCode  *int64
	MinDuration int64
	Sort        string
	Cursor      string
	EndTime     string
}

type accessCursor struct {
	Timestamp int64  `json:"timestamp"`
	EventID   string `json:"eventId"`
	Duration  int64  `json:"duration"`
	Sort      string `json:"sort"`
}

func oneOf(value string, options ...string) bool {
	for _, option := range options {
		if value == option {
			return true
		}
	}
	return false
}

// parseAccessListQuery 对齐 MonApiAccessQueryDto 校验, 两端均可筛选共享的 Go/Nest 日志
func parseAccessListQuery(c *gin.Context) (accessListQuery, error) {
	query := accessListQuery{Path: c.Query("path"), Method: c.Query("method"), Runtime: c.Query("runtime"), State: c.Query("state"),
		Sort: c.DefaultQuery("sort", "time"), Cursor: c.Query("cursor"), EndTime: c.Query("endTime")}
	var ok bool
	if query.Hours, ok = queryInt(c, "hours", 24, 1, accessRetentionHours); !ok {
		return query, badRequest("hours must not be greater than 2160")
	}
	if query.PageSize, ok = queryInt(c, "pageSize", 100, 1, 1000); !ok {
		return query, badRequest("pageSize must not be greater than 1000")
	}
	if query.MinDuration, ok = queryInt(c, "minDuration", 0, 0, apiAccessMaxThreshold); !ok {
		return query, badRequest("minDuration must not be greater than 4294967295")
	}
	if _, exists := c.GetQuery("statusCode"); exists && c.Query("statusCode") != "" {
		status, valid := queryInt(c, "statusCode", 0, 0, 599)
		if !valid {
			return query, badRequest("statusCode must not be greater than 599")
		}
		query.StatusCode = &status
	}
	switch {
	case len(query.Path) > 512:
		return query, badRequest("path must be shorter than or equal to 512 characters")
	case query.Method != "" && !isAPIAccessMethod(query.Method):
		return query, badRequest("method must be one of the following values: , GET, POST, PUT, PATCH, DELETE, HEAD, OPTIONS")
	case !oneOf(query.Runtime, "", "nestjs", "go", "rust"):
		return query, badRequest("runtime must be one of the following values: , nestjs, go, rust")
	case !oneOf(query.State, "", "slow", "normal", "exempt"):
		return query, badRequest("state must be one of the following values: , slow, normal, exempt")
	case !oneOf(query.Sort, "time", "duration"):
		return query, badRequest("sort must be one of the following values: time, duration")
	case len(query.Cursor) > 512:
		return query, badRequest("cursor must be shorter than or equal to 512 characters")
	case query.EndTime != "" && (len(query.EndTime) > 40 || !accessEndTimeRe.MatchString(query.EndTime)):
		return query, badRequest("endTime must be a valid ISO 8601 date string")
	}
	return query, nil
}

func chDateTime64(t time.Time) string { return t.UTC().Format("2006-01-02 15:04:05.000") }

func (s *apiAccessService) list(ctx context.Context, query accessListQuery) (gin.H, error) {
	end := time.Now()
	if query.EndTime != "" {
		parsed, err := time.Parse(time.RFC3339Nano, query.EndTime)
		if err != nil {
			return nil, badRequest("查询截止时间无效")
		}
		end = parsed
	}
	now := time.Now()
	if end.After(now.Add(time.Minute)) || end.Before(now.Add(-accessRetentionHours*time.Hour)) {
		return nil, badRequest("查询截止时间无效")
	}
	end = end.Truncate(time.Millisecond)
	conditions := []string{"event_time >= {start:DateTime64(3)}", "event_time <= {end:DateTime64(3)}"}
	params := map[string]any{"start": chDateTime64(end.Add(-time.Duration(query.Hours) * time.Hour)), "end": chDateTime64(end)}
	if query.Path != "" {
		conditions = append(conditions, "(positionCaseInsensitive(path,{path:String}) > 0 OR positionCaseInsensitive(route,{path:String}) > 0)")
		params["path"] = query.Path
	}
	if query.Method != "" {
		conditions = append(conditions, "method = {method:String}")
		params["method"] = query.Method
	}
	if query.Runtime != "" {
		conditions = append(conditions, "runtime = {runtime:String}")
		params["runtime"] = query.Runtime
	}
	if query.StatusCode != nil {
		conditions = append(conditions, "status_code = {status:UInt16}")
		params["status"] = *query.StatusCode
	}
	if query.MinDuration > 0 {
		conditions = append(conditions, "duration_ms >= {minimum:UInt32}")
		params["minimum"] = query.MinDuration
	}
	switch query.State {
	case "slow":
		conditions = append(conditions, "is_slow = 1")
	case "normal":
		conditions = append(conditions, "is_slow = 0 AND exemption = ''")
	case "exempt":
		conditions = append(conditions, "exemption != ''")
	}
	counts, queryErr := storage.query(ctx, "SELECT count() AS total,countIf(is_slow=1) AS slow,countIf(exemption!='') AS exempt,max(duration_ms) AS maxDuration FROM "+
		accessLogTable+" WHERE "+strings.Join(conditions, " AND "), params)
	if queryErr != nil {
		return nil, queryErr
	}
	if query.Cursor != "" {
		cursor, err := decodeAccessCursor(query.Cursor, query.Sort, end)
		if err != nil {
			return nil, err
		}
		params["cursorTime"] = chDateTime64(time.UnixMilli(cursor.Timestamp))
		params["cursorId"] = cursor.EventID
		if query.Sort == "duration" {
			conditions = append(conditions, "(duration_ms,event_time,event_id) < ({cursorDuration:UInt32},{cursorTime:DateTime64(3)},{cursorId:String})")
			params["cursorDuration"] = cursor.Duration
		} else {
			conditions = append(conditions, "(event_time,event_id) < ({cursorTime:DateTime64(3)},{cursorId:String})")
		}
	}
	params["limit"] = query.PageSize + 1
	order := "event_time DESC,event_id DESC"
	if query.Sort == "duration" {
		order = "duration_ms DESC," + order
	}
	result, queryErr := storage.query(ctx, "SELECT toUnixTimestamp64Milli(event_time) AS timestamp,event_id,runtime,worker_id,method,path,route,query,request_params,user_id,status_code,duration_ms,threshold_ms,is_slow,exemption,aborted,client_ip,user_agent,trace_id,client_request_id FROM "+
		accessLogTable+" WHERE "+strings.Join(conditions, " AND ")+" ORDER BY "+order+" LIMIT {limit:UInt32}", params)
	if queryErr != nil {
		return nil, queryErr
	}
	hasNext := int64(len(result)) > query.PageSize
	if hasNext {
		result = result[:query.PageSize]
	}
	for _, row := range result {
		row["timestamp"] = toInt64(row["timestamp"])
	}
	nextCursor := ""
	if hasNext && len(result) > 0 {
		last := result[len(result)-1]
		raw, err := json.Marshal(accessCursor{Timestamp: last["timestamp"].(int64), EventID: toText(last["event_id"]), Duration: toInt64(last["duration_ms"]), Sort: query.Sort})
		if err != nil {
			return nil, err
		}
		nextCursor = base64.RawURLEncoding.EncodeToString(raw)
	}
	var total, slow, exempt, maxDuration int64
	if len(counts) > 0 {
		total, slow, exempt, maxDuration = toInt64(counts[0]["total"]), toInt64(counts[0]["slow"]), toInt64(counts[0]["exempt"]), toInt64(counts[0]["maxDuration"])
	}
	return gin.H{"rows": result, "total": total, "nextCursor": nextCursor, "endTime": isoTime(end),
		"summary": gin.H{"slow": slow, "exempt": exempt, "maxDuration": maxDuration}}, nil
}

func decodeAccessCursor(text, sort string, end time.Time) (accessCursor, error) {
	invalid := badRequest("分页游标无效")
	if !accessCursorTextRe.MatchString(text) {
		return accessCursor{}, invalid
	}
	raw, err := base64.RawURLEncoding.DecodeString(strings.TrimRight(text, "="))
	if err != nil {
		return accessCursor{}, invalid
	}
	var cursor accessCursor
	if err := json.Unmarshal(raw, &cursor); err != nil {
		return accessCursor{}, invalid
	}
	if cursor.Sort != sort || cursor.Timestamp <= 0 || cursor.Timestamp > end.UnixMilli() || cursor.Duration < 0 ||
		cursor.Duration > apiAccessMaxThreshold || !uuidRe.MatchString(cursor.EventID) {
		return accessCursor{}, invalid
	}
	return cursor, nil
}

type accessSelectedEvent struct {
	Timestamp int64  `json:"timestamp"`
	EventID   string `json:"eventId"`
}

func validateAccessRecords(records []accessSelectedEvent) error {
	if len(records) < 1 || len(records) > 1000 {
		return badRequest("records must contain between 1 and 1000 elements")
	}
	for _, record := range records {
		if record.Timestamp < 1 || record.Timestamp > 10413791999999 {
			return badRequest("records.timestamp must not be greater than 10413791999999")
		}
		if !uuidRe.MatchString(record.EventID) {
			return badRequest("records.eventId must match /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i regular expression")
		}
	}
	return nil
}

func (s *apiAccessService) deleteLogs(ctx context.Context, records []accessSelectedEvent) error {
	start, end := records[0].Timestamp, records[0].Timestamp
	params := map[string]any{}
	tuples := make([]string, 0, len(records))
	for index, record := range records {
		start, end = min(start, record.Timestamp), max(end, record.Timestamp)
		params[fmt.Sprintf("time%d", index)] = isoTime(time.UnixMilli(record.Timestamp))
		params[fmt.Sprintf("id%d", index)] = strings.ToLower(record.EventID)
		tuples = append(tuples, fmt.Sprintf("(parseDateTime64BestEffort({time%d:String}),{id%d:String})", index, index))
	}
	params["start"], params["end"] = isoTime(time.UnixMilli(start)), isoTime(time.UnixMilli(end))
	return mutateLogs(ctx, "DELETE FROM "+accessLogTable+" WHERE event_time >= parseDateTime64BestEffort({start:String}) AND event_time <= parseDateTime64BestEffort({end:String}) AND (event_time,event_id) IN ("+
		strings.Join(tuples, ",")+") SETTINGS lightweight_deletes_sync = 1", params)
}

var errMutationUnconfirmed = errors.New("日志清理结果未确认,请刷新核对")

// mutateLogs 失败统一 503(对齐 Nest ServiceUnavailableException), 原因进日志
func mutateLogs(ctx context.Context, query string, params map[string]any) error {
	ctx, cancel := context.WithTimeout(ctx, 30*time.Second)
	defer cancel()
	if err := storage.command(ctx, query, params); err != nil {
		monitorLog.Errorf("[APILog] 日志清理失败: %+v", err)
		return errMutationUnconfirmed
	}
	return nil
}

func writeMutationResult(c *gin.Context, err error, created bool) {
	switch {
	case errors.Is(err, errMutationUnconfirmed):
		response.FailStatus(c, http.StatusServiceUnavailable, http.StatusServiceUnavailable, err.Error())
	case err != nil:
		respondErr(c, err)
	case created:
		response.Created(c)
	default:
		response.Ok(c)
	}
}

type apiAccessHandler struct{ service *apiAccessService }

func (h *apiAccessHandler) list(c *gin.Context) {
	query, err := parseAccessListQuery(c)
	if err != nil {
		respondErr(c, err)
		return
	}
	result, err := h.service.list(c.Request.Context(), query)
	if err != nil {
		respondErr(c, err)
		return
	}
	response.Ok(c, result)
}

func (h *apiAccessHandler) deleteLogs(c *gin.Context) {
	var input struct {
		Records []accessSelectedEvent `json:"records"`
	}
	if err := c.ShouldBindJSON(&input); err != nil {
		bindError(c, err)
		return
	}
	if err := validateAccessRecords(input.Records); err != nil {
		respondErr(c, err)
		return
	}
	writeMutationResult(c, h.service.deleteLogs(c.Request.Context(), input.Records), true)
}

func (h *apiAccessHandler) clearLogs(c *gin.Context) {
	writeMutationResult(c, mutateLogs(c.Request.Context(), "TRUNCATE TABLE "+accessLogTable+" SETTINGS max_table_size_to_drop = 0", nil), false)
}

func (h *apiAccessHandler) getConfig(c *gin.Context) {
	cfg, err := h.service.loadConfig(c.Request.Context())
	if err != nil {
		respondErr(c, err)
		return
	}
	response.Ok(c, cfg)
}

func (h *apiAccessHandler) saveConfig(c *gin.Context) {
	var input struct {
		Enabled       *bool                `json:"enabled"`
		ThresholdMs   *float64             `json:"thresholdMs"`
		IgnoreStreams *bool                `json:"ignoreStreams"`
		Exemptions    []apiAccessExemption `json:"exemptions"`
	}
	if err := c.ShouldBindJSON(&input); err != nil {
		bindError(c, err)
		return
	}
	switch {
	case input.Enabled == nil:
		response.FailStatus(c, 400, 400, "enabled must be a boolean value")
		return
	case input.ThresholdMs == nil || *input.ThresholdMs != math.Trunc(*input.ThresholdMs) || *input.ThresholdMs < 1 || *input.ThresholdMs > apiAccessMaxThreshold:
		response.FailStatus(c, 400, 400, "thresholdMs must be an integer number")
		return
	case input.IgnoreStreams == nil:
		response.FailStatus(c, 400, 400, "ignoreStreams must be a boolean value")
		return
	case input.Exemptions == nil || len(input.Exemptions) > 100:
		response.FailStatus(c, 400, 400, "exemptions must be an array")
		return
	}
	cfg, err := h.service.saveConfig(c.Request.Context(), apiAccessConfig{Enabled: *input.Enabled, ThresholdMs: int64(*input.ThresholdMs),
		IgnoreStreams: *input.IgnoreStreams, Exemptions: input.Exemptions})
	if err != nil {
		respondErr(c, err)
		return
	}
	response.Ok(c, cfg)
}
