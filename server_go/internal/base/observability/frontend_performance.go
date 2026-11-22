package observability

import (
	"context"
	"crypto/sha256"
	"database/sql"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"math"
	"mime"
	"net"
	"net/http"
	"net/url"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"

	"github.com/ClickHouse/clickhouse-go/v2"
	"github.com/gin-gonic/gin"
	"github.com/go-redis/redis/v8"
	"github.com/google/uuid"
	"gorm.io/gorm"
	"gorm.io/gorm/clause"
	"server_go/config"
	"server_go/internal/base/middleware"
	"server_go/internal/base/rediskey"
	"server_go/internal/base/tenant"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
	"server_go/pkg/response"
	"server_go/pkg/types"
)

// MonFrontendConfig is independent of relay configuration and administrator API keys.
type MonFrontendConfig struct {
	ID     uint8  `gorm:"column:id;primaryKey;autoIncrement:false;type:tinyint unsigned" json:"id"`
	Config string `gorm:"column:config;type:json;not null" json:"config"`
	types.SysBaseEntity
}

func (MonFrontendConfig) TableName() string { return "mon_frontend_config" }

type FrontendProject struct {
	ID      string   `json:"id"`
	Name    string   `json:"name"`
	Enabled bool     `json:"enabled"`
	Origins []string `json:"origins"`
}
type FrontendAlerts struct {
	Enabled            bool               `json:"enabled"`
	MinSamples         int                `json:"minSamples"`
	WindowMinutes      int                `json:"windowMinutes"`
	ConsecutiveWindows int                `json:"consecutiveWindows"`
	Thresholds         map[string]float64 `json:"thresholds"`
}
type FrontendConfig struct {
	Enabled  bool              `json:"enabled"`
	Projects []FrontendProject `json:"projects"`
	Alerts   FrontendAlerts    `json:"alerts"`
}
type FrontendEvent struct {
	ID            string                 `json:"id"`
	OccurredAt    int64                  `json:"occurredAt"`
	UpdatedAt     int64                  `json:"updatedAt"`
	Metric        string                 `json:"metric"`
	Value         float64                `json:"value"`
	SampleClass   string                 `json:"sampleClass"`
	SampleRate    float64                `json:"sampleRate"`
	Route         string                 `json:"route"`
	Action        string                 `json:"action"`
	Device        string                 `json:"device"`
	Browser       string                 `json:"browser"`
	PageSize      int                    `json:"pageSize"`
	DurationParts map[string]float64     `json:"durationParts"`
	Attribution   map[string]interface{} `json:"attribution"`
	RequestID     string                 `json:"requestId"`
	TraceID       string                 `json:"traceId"`
	Status        int                    `json:"status"`
	Capabilities  []string               `json:"capabilities"`
}
type FrontendBatch struct {
	Project     string          `json:"project"`
	App         string          `json:"app"`
	Environment string          `json:"environment"`
	Release     string          `json:"release"`
	SessionID   string          `json:"sessionId"`
	Events      []FrontendEvent `json:"events"`
}

// Required scalar fields cannot silently turn JSON null/missing into Go zero values.
func frontendRequireJSON(data []byte, fields ...string) error {
	var raw map[string]json.RawMessage
	if err := json.Unmarshal(data, &raw); err != nil {
		return err
	}
	if raw == nil {
		return errors.New("必须是JSON对象")
	}
	for _, field := range fields {
		value, ok := raw[field]
		if !ok || string(value) == "null" {
			return fmt.Errorf("缺少字段 %s", field)
		}
	}
	return nil
}
func (b *FrontendBatch) UnmarshalJSON(data []byte) error {
	if err := frontendRequireJSON(data, "project", "app", "environment", "release", "sessionId", "events"); err != nil {
		return err
	}
	type plain FrontendBatch
	return json.Unmarshal(data, (*plain)(b))
}
func (e *FrontendEvent) UnmarshalJSON(data []byte) error {
	if err := frontendRequireJSON(data, "id", "occurredAt", "updatedAt", "metric", "value", "sampleClass", "sampleRate", "route", "device", "browser"); err != nil {
		return err
	}
	type plain FrontendEvent
	return json.Unmarshal(data, (*plain)(e))
}
func (c *FrontendConfig) UnmarshalJSON(data []byte) error {
	if err := frontendRequireJSON(data, "enabled", "projects", "alerts"); err != nil {
		return err
	}
	type plain FrontendConfig
	return json.Unmarshal(data, (*plain)(c))
}
func (p *FrontendProject) UnmarshalJSON(data []byte) error {
	if err := frontendRequireJSON(data, "id", "name", "enabled", "origins"); err != nil {
		return err
	}
	type plain FrontendProject
	return json.Unmarshal(data, (*plain)(p))
}
func (a *FrontendAlerts) UnmarshalJSON(data []byte) error {
	if err := frontendRequireJSON(data, "enabled", "minSamples", "windowMinutes", "consecutiveWindows", "thresholds"); err != nil {
		return err
	}
	type plain FrontendAlerts
	return json.Unmarshal(data, (*plain)(a))
}

var frontendIdentifier = regexp.MustCompile(`^[A-Za-z0-9][A-Za-z0-9_.:-]*$`)
var frontendMetrics = map[string]bool{"LCP": true, "INP": true, "CLS": true, "FCP": true, "TTFB": true, "route_ready": true, "action": true, "http": true, "longtask": true, "loaf": true, "dom_nodes": true, "vue_components": true}

func frontendText(value string, max int, empty bool) bool {
	return (empty || value != "") && len(value) <= max && !strings.ContainsFunc(value, func(r rune) bool { return r < 32 || r == 127 })
}
func frontendID(value string, max int, empty bool) bool {
	return frontendText(value, max, empty) && (value == "" || frontendIdentifier.MatchString(value))
}
func frontendNumber(value, min, max float64) bool {
	return !math.IsNaN(value) && !math.IsInf(value, 0) && value >= min && value <= max
}
func DefaultFrontendConfig() FrontendConfig {
	return FrontendConfig{true, []FrontendProject{{"qadmin", "qadmin", true, []string{}}}, FrontendAlerts{true, 20, 15, 2, map[string]float64{"INP": 200, "LCP": 2500, "CLS": 0.1, "route_ready": 2000, "action": 1000, "http": 2000}}}
}
func frontendOrigin(value string) (string, error) {
	u, err := url.Parse(value)
	if err != nil || u.Host == "" || (u.Scheme != "http" && u.Scheme != "https") || u.User != nil || (u.Path != "" && u.Path != "/") || u.RawQuery != "" || u.Fragment != "" {
		return "", errors.New("来源必须是 HTTP(S) Origin")
	}
	host := strings.ToLower(u.Host)
	if (u.Scheme == "http" && u.Port() == "80") || (u.Scheme == "https" && u.Port() == "443") {
		host = strings.ToLower(u.Hostname())
		if strings.Contains(host, ":") {
			host = "[" + host + "]"
		}
	}
	return u.Scheme + "://" + host, nil
}
func ValidateFrontendConfig(c FrontendConfig) error {
	if len(c.Projects) < 1 || len(c.Projects) > 32 || c.Alerts.MinSamples < 2 || c.Alerts.MinSamples > 100000 || c.Alerts.WindowMinutes < 5 || c.Alerts.WindowMinutes > 60 || c.Alerts.ConsecutiveWindows < 2 || c.Alerts.ConsecutiveWindows > 4 || c.Alerts.Thresholds == nil {
		return errors.New("前端性能配置无效")
	}
	ids := map[string]bool{}
	for i, p := range c.Projects {
		if !frontendID(p.ID, 64, false) || !frontendText(p.Name, 128, false) || ids[p.ID] || p.Origins == nil || len(p.Origins) > 20 {
			return errors.New("项目配置无效")
		}
		ids[p.ID] = true
		for j, o := range p.Origins {
			normalized, err := frontendOrigin(o)
			if err != nil || len(o) > 256 {
				return errors.New("项目来源无效")
			}
			c.Projects[i].Origins[j] = normalized
		}
	}
	for metric, value := range c.Alerts.Thresholds {
		if !frontendMetrics[metric] || !frontendNumber(value, 0.000001, 86400000) {
			return errors.New("性能指标阈值无效")
		}
	}
	return nil
}
func ValidateFrontendBatch(b *FrontendBatch, now time.Time) error {
	if !frontendID(b.Project, 64, false) || !frontendID(b.App, 32, false) || !frontendID(b.Environment, 32, false) || !frontendText(b.Release, 128, true) || !frontendID(b.SessionID, 128, false) || len(b.Events) < 1 || len(b.Events) > 50 {
		return errors.New("性能上报参数无效")
	}
	ids := map[string]bool{}
	for i := range b.Events {
		e := &b.Events[i]
		if !frontendID(e.ID, 128, false) || ids[e.ID] || e.OccurredAt < now.Add(-29*24*time.Hour).UnixMilli() || e.OccurredAt > now.Add(time.Minute).UnixMilli() || e.UpdatedAt < e.OccurredAt || e.UpdatedAt > now.Add(time.Minute).UnixMilli() || !frontendMetrics[e.Metric] || !frontendNumber(e.Value, 0, 86400000) || !(e.SampleRate > 0 && e.SampleRate <= 1) || (e.SampleClass != "baseline" && e.SampleClass != "diagnostic") || !frontendText(e.Route, 256, false) || !strings.HasPrefix(e.Route, "/") || strings.ContainsAny(e.Route, "?#") || !frontendID(e.Action, 128, true) || !frontendID(e.Browser, 32, false) || !frontendID(e.RequestID, 128, true) || !frontendID(e.TraceID, 128, true) || e.PageSize < 0 || e.PageSize > 1000 || e.Status < 0 || e.Status > 65535 {
			return errors.New("性能事件字段无效")
		}
		ids[e.ID] = true
		if e.Device != "desktop" && e.Device != "mobile" && e.Device != "tablet" && e.Device != "unknown" {
			return errors.New("性能设备类型无效")
		}
		if len(e.DurationParts) > 12 || len(e.Attribution) > 16 || len(e.Capabilities) > 20 {
			return errors.New("性能附加信息过多")
		}
		for k, v := range e.DurationParts {
			if !frontendID(k, 64, false) || !frontendNumber(v, 0, 86400000) {
				return errors.New("性能分段无效")
			}
		}
		for k, v := range e.Attribution {
			if !frontendID(k, 64, false) {
				return errors.New("性能附加字段无效")
			}
			switch value := v.(type) {
			case string:
				if !frontendText(value, 256, true) {
					return errors.New("性能附加文本无效")
				}
			case float64:
				if !frontendNumber(value, -86400000, 86400000) {
					return errors.New("性能附加数值无效")
				}
			case bool:
			default:
				return errors.New("性能附加信息只允许标量")
			}
		}
		for _, v := range e.Capabilities {
			if !frontendText(v, 64, false) {
				return errors.New("性能浏览器能力无效")
			}
		}
		if e.DurationParts == nil {
			e.DurationParts = map[string]float64{}
		}
		if e.Attribution == nil {
			e.Attribution = map[string]interface{}{}
		}
		if e.Capabilities == nil {
			e.Capabilities = []string{}
		}
		meta, _ := json.Marshal(e.Attribution)
		if len(meta) > 4096 {
			return errors.New("性能附加信息超过4KiB")
		}
	}
	encoded, _ := json.Marshal(b)
	if len(encoded) > 65536 {
		return errors.New("性能上报超过64KiB")
	}
	return nil
}
func FrontendOriginAllowed(c FrontendConfig, project, origin, own string) bool {
	if !c.Enabled {
		return false
	}
	o, err := frontendOrigin(origin)
	if err != nil {
		return false
	}
	for _, p := range c.Projects {
		if p.ID != project || !p.Enabled {
			continue
		}
		if len(p.Origins) == 0 {
			self, e := frontendOrigin(own)
			return e == nil && self == o
		}
		for _, allowed := range p.Origins {
			if allowed == o {
				return true
			}
		}
	}
	return false
}

type FrontendObservabilityService struct {
	DB         *gorm.DB
	CH         *sql.DB
	mu         sync.Mutex
	config     *FrontendConfig
	configAt   time.Time
	generation uint64
	cancel     context.CancelFunc
	done       chan struct{}
}

func NewFrontendObservabilityService(db *gorm.DB, ch *sql.DB) *FrontendObservabilityService {
	return &FrontendObservabilityService{DB: db, CH: ch}
}
func (s *FrontendObservabilityService) GetConfig(ctx context.Context, force bool) (FrontendConfig, error) {
	s.mu.Lock()
	if !force && s.config != nil && time.Since(s.configAt) < 10*time.Second {
		v := *s.config
		s.mu.Unlock()
		return v, nil
	}
	generation := s.generation
	s.mu.Unlock()
	var row MonFrontendConfig
	err := s.DB.WithContext(ctx).First(&row, "`id` = ?", 1).Error
	c := DefaultFrontendConfig()
	if err != nil && !errors.Is(err, gorm.ErrRecordNotFound) {
		return c, err
	}
	if err == nil {
		c = FrontendConfig{}
		if err = json.Unmarshal([]byte(row.Config), &c); err != nil {
			return c, err
		}
		if err = ValidateFrontendConfig(c); err != nil {
			return c, err
		}
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	if generation == s.generation {
		s.config = &c
		s.configAt = time.Now()
	} else if s.config != nil {
		return *s.config, nil
	}
	return c, nil
}
func (s *FrontendObservabilityService) SaveConfig(ctx context.Context, c FrontendConfig) error {
	if err := ValidateFrontendConfig(c); err != nil {
		return err
	}
	encoded, err := json.Marshal(c)
	if err != nil {
		return err
	}
	row := MonFrontendConfig{ID: 1, Config: string(encoded)}
	if err = s.DB.WithContext(ctx).Clauses(clause.OnConflict{Columns: []clause.Column{{Name: "id"}}, DoUpdates: clause.AssignmentColumns([]string{"config", "update_time"})}).Create(&row).Error; err != nil {
		return err
	}
	s.mu.Lock()
	s.config = &c
	s.configAt = time.Now()
	s.generation++
	s.mu.Unlock()
	return nil
}
func (s *FrontendObservabilityService) connection() (*sql.DB, error) {
	if s.CH == nil {
		return nil, errors.New("ClickHouse not available")
	}
	return s.CH, nil
}
func (s *FrontendObservabilityService) Ingest(ctx context.Context, b FrontendBatch, origin, own string) error {
	if err := ValidateFrontendBatch(&b, time.Now()); err != nil {
		return err
	}
	c, err := s.GetConfig(ctx, false)
	if err != nil {
		return err
	}
	if !FrontendOriginAllowed(c, b.Project, origin, own) {
		return errFrontendOrigin
	}
	db, err := s.connection()
	if err != nil {
		return err
	}
	ctx, cancel := context.WithTimeout(ctx, 8*time.Second)
	defer cancel()
	values := make([]string, 0, len(b.Events))
	args := make([]interface{}, 0, len(b.Events)*21)
	hours := map[int64]bool{}
	for _, e := range b.Events {
		payload, _ := json.Marshal(e)
		values = append(values, "(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)")
		args = append(args, time.UnixMilli(e.OccurredAt).UTC(), uint64(e.UpdatedAt), e.ID, b.Project, b.App, b.Environment, b.Release, b.SessionID, e.Metric, e.Value, e.SampleClass, e.SampleRate, e.Route, e.Action, e.Device, e.Browser, uint16(e.PageSize), uint16(e.Status), e.RequestID, e.TraceID, string(payload))
		hours[e.OccurredAt/3600000*3600] = true
	}
	_, err = db.ExecContext(ctx, "INSERT INTO mon_frontend_event (occurred_at,updated_at,id,project,app,environment,release,session_id,metric,value,sample_class,sample_rate,route,action,device,browser,page_size,status,request_id,trace_id,payload) VALUES "+strings.Join(values, ","), args...)
	if err != nil {
		return err
	}
	marks := make([]interface{}, 0, len(hours))
	for h := range hours {
		marks = append(marks, strconv.FormatInt(h, 10))
	}
	return rds.Client.Eval(ctx, frontendMarkDirty, []string{rediskey.FrontendDirtyKey, rediskey.FrontendRevisionKey}, marks...).Err()
}

var errFrontendOrigin = errors.New("此项目或来源未开启前端性能采集")

type FrontendQuery struct {
	Project, App, Environment, Route, Action, Metric, Release, Device, Browser, SampleClass, Sort, Order string
	Hours, Page, Limit                                                                                   int
	PageSize                                                                                             *int
}

func frontendParseQuery(c *gin.Context) (FrontendQuery, error) {
	q := FrontendQuery{Project: c.DefaultQuery("project", "qadmin"), App: c.Query("app"), Environment: c.DefaultQuery("environment", "production"), Route: c.Query("route"), Action: c.Query("action"), Metric: c.Query("metric"), Release: c.Query("release"), Device: c.Query("device"), Browser: c.Query("browser"), SampleClass: c.Query("sampleClass"), Sort: c.Query("sort"), Order: c.DefaultQuery("order", "desc")}
	if raw, exists := c.GetQuery("pageSize"); exists {
		value, err := strconv.Atoi(raw)
		if err != nil || value < 0 || value > 1000 {
			return q, errors.New("分页大小无效")
		}
		q.PageSize = &value
	}
	for _, entry := range []struct {
		name, def string
		target    *int
		max       int
	}{{"hours", "24", &q.Hours, 4320}, {"page", "1", &q.Page, 10000}, {"limit", "50", &q.Limit, 1000}} {
		v, e := strconv.Atoi(c.DefaultQuery(entry.name, entry.def))
		if e != nil || v < 1 || v > entry.max {
			return q, errors.New("性能分页或时间范围无效")
		}
		*entry.target = v
	}
	if !frontendID(q.Action, 128, true) || (q.Device != "" && q.Device != "desktop" && q.Device != "mobile" && q.Device != "tablet" && q.Device != "unknown") {
		return q, errors.New("性能筛选条件无效")
	}
	if !frontendID(q.Project, 64, false) || !frontendID(q.App, 32, true) || !frontendID(q.Environment, 32, false) || !frontendText(q.Route, 256, true) || !frontendText(q.Release, 128, true) || !frontendID(q.Browser, 32, true) || (q.Metric != "" && !frontendMetrics[q.Metric]) || (q.Order != "asc" && q.Order != "desc") || (q.SampleClass != "" && q.SampleClass != "baseline" && q.SampleClass != "diagnostic") || (!frontendID(q.Device, 32, true)) {
		return q, errors.New("性能筛选条件无效")
	}
	return q, nil
}
func frontendFilters(q FrontendQuery, args *[]interface{}) string {
	clauses := []string{}
	if q.PageSize != nil {
		clauses = append(clauses, "page_size=@pageSize")
		*args = append(*args, clickhouse.Named("pageSize", *q.PageSize))
	}
	for _, f := range []struct{ k, v string }{{"project", q.Project}, {"app", q.App}, {"environment", q.Environment}, {"route", q.Route}, {"action", q.Action}, {"metric", q.Metric}, {"release", q.Release}, {"device", q.Device}, {"browser", q.Browser}} {
		if f.v != "" {
			clauses = append(clauses, "`"+f.k+"`=@"+f.k)
			*args = append(*args, clickhouse.Named(f.k, f.v))
		}
	}
	if len(clauses) == 0 {
		return "1"
	}
	return strings.Join(clauses, " AND ")
}
func (s *FrontendObservabilityService) query(ctx context.Context, query string, args ...interface{}) ([]map[string]interface{}, error) {
	db, err := s.connection()
	if err != nil {
		return nil, err
	}
	ctx, cancel := context.WithTimeout(ctx, 8*time.Second)
	defer cancel()
	rows, err := db.QueryContext(ctx, query, args...)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	cols, err := rows.Columns()
	if err != nil {
		return nil, err
	}
	out := []map[string]interface{}{}
	for rows.Next() {
		values := make([]interface{}, len(cols))
		ptr := make([]interface{}, len(cols))
		for i := range values {
			ptr[i] = &values[i]
		}
		if err = rows.Scan(ptr...); err != nil {
			return nil, err
		}
		row := map[string]interface{}{}
		for i, k := range cols {
			switch v := values[i].(type) {
			case []byte:
				row[k] = string(v)
			default:
				row[k] = v
			}
		}
		out = append(out, row)
	}
	return out, rows.Err()
}
func frontendFloat(v interface{}) float64 {
	switch n := v.(type) {
	case float64:
		return n
	case uint64:
		return float64(n)
	case uint32:
		return float64(n)
	case uint16:
		return float64(n)
	case uint8:
		return float64(n)
	case int64:
		return float64(n)
	case int:
		return float64(n)
	case string:
		f, _ := strconv.ParseFloat(n, 64)
		return f
	}
	return 0
}
func frontendString(v interface{}) string {
	if s, ok := v.(string); ok {
		return s
	}
	return fmt.Sprint(v)
}
func (s *FrontendObservabilityService) Events(ctx context.Context, q FrontendQuery) (map[string]interface{}, error) {
	if q.Hours > 720 {
		return nil, errors.New("性能明细仅保留30天")
	}
	sortField := "occurred_at"
	if q.Sort == "value" {
		sortField = "value"
	} else if q.Sort != "" && q.Sort != "occurredAt" {
		return nil, errors.New("明细排序字段无效")
	}
	args := []interface{}{clickhouse.Named("start", time.Now().UTC().Add(-time.Duration(q.Hours)*time.Hour)), clickhouse.Named("end", time.Now().UTC()), clickhouse.Named("limit", q.Limit), clickhouse.Named("offset", (q.Page-1)*q.Limit)}
	where := frontendFilters(q, &args) + " AND occurred_at>=@start AND occurred_at<=@end"
	if q.SampleClass != "" {
		where += " AND sample_class=@sampleClass"
		args = append(args, clickhouse.Named("sampleClass", q.SampleClass))
	}
	order := "DESC"
	if q.Order == "asc" {
		order = "ASC"
	}
	rows, err := s.query(ctx, "SELECT payload,project,app,environment,release,session_id AS sessionId FROM mon_frontend_event FINAL WHERE "+where+" ORDER BY "+sortField+" "+order+",occurred_at "+order+",id "+order+",project,app,environment LIMIT @limit OFFSET @offset", args...)
	if err != nil {
		return nil, err
	}
	totals, err := s.query(ctx, "SELECT count() AS total FROM mon_frontend_event FINAL WHERE "+where, args...)
	if err != nil {
		return nil, err
	}
	for _, row := range rows {
		var event map[string]interface{}
		if err = json.Unmarshal([]byte(frontendString(row["payload"])), &event); err != nil {
			return nil, err
		}
		delete(row, "payload")
		for k, v := range event {
			row[k] = v
		}
	}
	return map[string]interface{}{"rows": rows, "total": frontendFloat(totals[0]["total"])}, nil
}

type FrontendObservabilityHandler struct{ Service *FrontendObservabilityService }

func frontendOwnOrigin(c *gin.Context) string {
	scheme := "http"
	host, _, _ := net.SplitHostPort(c.Request.RemoteAddr)
	ip := net.ParseIP(host)
	if c.Request.TLS != nil || ip != nil && ip.IsLoopback() && c.GetHeader("X-Forwarded-Proto") == "https" {
		scheme = "https"
	}
	return scheme + "://" + c.Request.Host
}

func (h *FrontendObservabilityHandler) failure(c *gin.Context, err error) {
	logger.L.Errorf("[FrontendObservability] %v", err)
	response.FailStatus(c, 503, 503, "前端性能数据暂不可用")
}
func (h *FrontendObservabilityHandler) Ingest(c *gin.Context) {
	mediaType, _, mediaErr := mime.ParseMediaType(c.GetHeader("Content-Type"))
	if mediaErr != nil || mediaType != "application/json" {
		response.FailStatus(c, 415, 415, "前端性能上报仅支持 application/json")
		return
	}
	c.Request.Body = http.MaxBytesReader(c.Writer, c.Request.Body, 65536)
	var b FrontendBatch
	dec := json.NewDecoder(c.Request.Body)
	if err := dec.Decode(&b); err != nil {
		response.ValidationFailed(c, "性能上报格式无效或超过64KiB")
		return
	}
	if err := dec.Decode(new(interface{})); err != io.EOF {
		response.ValidationFailed(c, "性能上报仅允许一个JSON对象")
		return
	}
	if err := ValidateFrontendBatch(&b, time.Now()); err != nil {
		response.ValidationFailed(c, err.Error())
		return
	}
	err := h.Service.Ingest(c.Request.Context(), b, c.GetHeader("Origin"), frontendOwnOrigin(c))
	if errors.Is(err, errFrontendOrigin) {
		response.FailStatus(c, 403, 403, err.Error())
		return
	}
	if err != nil {
		h.failure(c, err)
		return
	}
	response.Ok(c, gin.H{"accepted": len(b.Events)})
}

// Installed before listen. Browser collection is cross-origin only for registered origins.
var frontendCORSService *FrontendObservabilityService

func FrontendCORS(c *gin.Context) bool {
	if frontendCORSService == nil || !strings.HasSuffix(c.Request.URL.Path, "/monitor/frontend/events") || (c.Request.Method != "POST" && c.Request.Method != "OPTIONS") {
		return false
	}
	config, err := frontendCORSService.GetConfig(c.Request.Context(), false)
	allowed := false
	if err == nil {
		for _, project := range config.Projects {
			if FrontendOriginAllowed(config, project.ID, c.GetHeader("Origin"), frontendOwnOrigin(c)) {
				allowed = true
				break
			}
		}
	}
	if !allowed {
		c.AbortWithStatus(http.StatusForbidden)
		return true
	}
	c.Header("Access-Control-Allow-Origin", c.GetHeader("Origin"))
	c.Header("Vary", "Origin")
	c.Header("Access-Control-Allow-Headers", "Content-Type")
	c.Header("Access-Control-Allow-Methods", "POST, OPTIONS")
	c.Header("Access-Control-Max-Age", "600")
	if c.Request.Method == "OPTIONS" {
		c.AbortWithStatus(http.StatusNoContent)
	} else {
		c.Next()
	}
	return true
}
func (h *FrontendObservabilityHandler) GetConfig(c *gin.Context) {
	v, e := h.Service.GetConfig(c.Request.Context(), true)
	if e != nil {
		h.failure(c, e)
		return
	}
	response.Ok(c, v)
}
func (h *FrontendObservabilityHandler) SaveConfig(c *gin.Context) {
	var v FrontendConfig
	if e := c.ShouldBindJSON(&v); e != nil {
		response.ValidationFailed(c, "配置格式无效")
		return
	}
	if e := ValidateFrontendConfig(v); e != nil {
		response.ValidationFailed(c, e.Error())
		return
	}
	if e := h.Service.SaveConfig(c.Request.Context(), v); e != nil {
		h.failure(c, e)
		return
	}
	response.Ok(c, v)
}
func (h *FrontendObservabilityHandler) Events(c *gin.Context) {
	q, e := frontendParseQuery(c)
	if e != nil || q.Hours > 720 || (q.Sort != "" && q.Sort != "occurredAt" && q.Sort != "value") {
		response.ValidationFailed(c, "明细筛选无效（最长30天）")
		return
	}
	v, e := h.Service.Events(c.Request.Context(), q)
	if e != nil {
		h.failure(c, e)
		return
	}
	response.Ok(c, v)
}
func (h *FrontendObservabilityHandler) Summary(c *gin.Context) {
	q, e := frontendParseQuery(c)
	if e != nil || (q.Sort != "" && q.Sort != "p75" && q.Sort != "p95" && q.Sort != "count" && q.Sort != "max" && q.Sort != "poorCount" && q.Sort != "pageSize" && q.Sort != "errorCount" && q.Sort != "errorRate") {
		response.ValidationFailed(c, "汇总筛选无效")
		return
	}
	v, e := h.Service.Summary(c.Request.Context(), q)
	if e != nil {
		h.failure(c, e)
		return
	}
	response.Ok(c, v)
}

var frontendDimensions = []string{"project", "app", "environment", "release", "route", "action", "metric", "device", "browser", "page_size"}

const frontendDimensionSQL = "project,app,environment,release,route,action,metric,device,browser,page_size"
const frontendBucketSQL = "if(value=0,0,1+toUInt32(floor(log(1+value*if(metric='CLS',1000,1))/log(1.01))))"
const frontendMarkDirty = "local t=redis.call('TIME'); local now=tonumber(t[1])*1000+math.floor(tonumber(t[2])/1000); local revision=math.max(now,tonumber(redis.call('GET',KEYS[2]) or '0')+1); redis.call('SET',KEYS[2],revision); for i=1,#ARGV do redis.call('ZADD',KEYS[1],revision,ARGV[i]) end; return revision"
const frontendRelease = "if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('DEL',KEYS[1]) end return 0"
const frontendCleanDirty = "local current=redis.call('ZSCORE',KEYS[1],ARGV[1]); if current and tonumber(current)<=tonumber(ARGV[2]) then return redis.call('ZREM',KEYS[1],ARGV[1]) end return 0"

func frontendQuantileSQL(f string) string {
	bucket := "histogram.1[indexOf(arrayCumSum(histogram.2),arrayFirst(x -> x >= ceil(count*" + f + "),arrayCumSum(histogram.2)))]"
	return "least(max,if(" + bucket + "=0,0,(pow(1.01," + bucket + ")-1)/if(metric='CLS',1000,1)))"
}
func frontendPercentilesSQL() string {
	return frontendQuantileSQL("0.5") + " AS p50," + frontendQuantileSQL("0.75") + " AS p75," + frontendQuantileSQL("0.95") + " AS p95"
}
func frontendAggregateSQL(source, group string) string {
	return "SELECT " + group + ",sum(n) AS count,sum(failures) AS errorCount,max(maximum) AS max,sumMap(buckets,counts) AS histogram FROM (" + source + ") GROUP BY " + group
}
func (s *FrontendObservabilityService) Summary(ctx context.Context, q FrontendQuery) (map[string]interface{}, error) {
	c, err := s.GetConfig(ctx, false)
	if err != nil {
		return nil, err
	}
	now := time.Now().Unix()
	args := []interface{}{clickhouse.Named("startHour", (now-int64(q.Hours)*3600)/3600*3600), clickhouse.Named("endHour", now/3600*3600), clickhouse.Named("limit", q.Limit), clickhouse.Named("offset", (q.Page-1)*q.Limit)}
	fields := []string{}
	for _, f := range frontendDimensions {
		fields = append(fields, "h.`"+f+"`")
	}
	unpack := "SELECT h.hour," + strings.Join(fields, ",") + ",h.count AS n,h.error_count AS failures,h.maximum,h.buckets,h.counts FROM mon_frontend_hourly AS h FINAL INNER JOIN (SELECT hour,revision FROM mon_frontend_hour_commit FINAL WHERE hour>=toDateTime(@startHour,'UTC') AND hour<=toDateTime(@endHour,'UTC')) AS c ON h.hour=c.hour AND h.revision=c.revision WHERE h.hour>=toDateTime(@startHour,'UTC') AND h.hour<=toDateTime(@endHour,'UTC')"
	source := "SELECT * FROM (" + unpack + ") WHERE " + frontendFilters(q, &args)
	grouped := frontendAggregateSQL(source, frontendDimensionSQL)
	cases := []string{}
	names := []string{}
	for m := range c.Alerts.Thresholds {
		names = append(names, m)
	}
	sort.Strings(names)
	for i, m := range names {
		k := "threshold" + strconv.Itoa(i)
		args = append(args, clickhouse.Named(k, c.Alerts.Thresholds[m]))
		cases = append(cases, "metric='"+m+"',@"+k)
	}
	threshold := "1e100"
	if len(cases) > 0 {
		threshold = "multiIf(" + strings.Join(cases, ",") + ",1e100)"
	}
	poor := "arraySum(arrayMap((bucket,n) -> if(least(max,if(bucket=0,0,(pow(1.01,bucket)-1)/if(metric='CLS',1000,1)))>" + threshold + ",n,0),histogram.1,histogram.2)) AS poorCount"
	field := q.Sort
	if field == "" {
		field = "p95"
	}
	if field == "pageSize" {
		field = "page_size"
	}
	if field != "p95" && field != "p75" && field != "count" && field != "max" && field != "poorCount" && field != "page_size" && field != "errorCount" && field != "errorRate" {
		return nil, errors.New("汇总排序无效")
	}
	order := "DESC"
	if q.Order == "asc" {
		order = "ASC"
	}
	rows, err := s.query(ctx, "SELECT "+frontendDimensionSQL+",count,errorCount,if(metric='http',errorCount/count,NULL) AS errorRate,max,"+frontendPercentilesSQL()+","+poor+" FROM ("+grouped+") ORDER BY "+field+" "+order+","+frontendDimensionSQL+" LIMIT @limit OFFSET @offset", args...)
	if err != nil {
		return nil, err
	}
	totals, err := s.query(ctx, "SELECT count() AS total FROM ("+grouped+")", args...)
	if err != nil {
		return nil, err
	}
	trend, err := s.query(ctx, "SELECT formatDateTime(hour,'%Y-%m-%dT%H:%i:%SZ','UTC') AS hourLabel,project,app,environment,page_size,metric,count,errorCount,"+frontendPercentilesSQL()+" FROM ("+frontendAggregateSQL(source, "hour,project,app,environment,page_size,metric")+") ORDER BY hour,project,app,environment,metric LIMIT 60001", args...)
	if err != nil {
		return nil, err
	}
	releases, err := s.query(ctx, "SELECT project,app,environment,page_size,release,metric,count,errorCount,"+frontendPercentilesSQL()+" FROM ("+frontendAggregateSQL(source, "project,app,environment,page_size,release,metric")+") ORDER BY count DESC,project,app,environment,release,metric LIMIT 201", args...)
	if err != nil {
		return nil, err
	}
	alerts, err := s.Alerts(ctx, c, &q)
	if err != nil {
		return nil, err
	}
	for _, row := range trend {
		row["hour"] = row["hourLabel"]
		delete(row, "hourLabel")
	}
	for _, collection := range [][]map[string]interface{}{rows, trend, releases} {
		for _, row := range collection {
			row["pageSize"] = row["page_size"]
			delete(row, "page_size")
			row["errorRate"] = nil
			if row["metric"] == "http" && frontendFloat(row["count"]) > 0 {
				row["errorRate"] = frontendFloat(row["errorCount"]) / frontendFloat(row["count"])
			} else {
				row["errorCount"] = nil
			}
		}
	}
	trendTruncated, releaseTruncated := len(trend) > 60000, len(releases) > 200
	if trendTruncated {
		trend = trend[:60000]
	}
	if releaseTruncated {
		releases = releases[:200]
	}
	pending, err := rds.Client.ZCard(ctx, rediskey.FrontendDirtyKey).Result()
	if err != nil {
		return nil, err
	}
	errorsMap, err := rds.Client.HGetAll(ctx, rediskey.FrontendRollupErrorsKey).Result()
	if err != nil {
		return nil, err
	}
	rollupErrors := []map[string]string{}
	for hour, message := range errorsMap {
		stamp, _ := strconv.ParseInt(hour, 10, 64)
		rollupErrors = append(rollupErrors, map[string]string{"hour": time.Unix(stamp, 0).UTC().Format(time.RFC3339), "error": message})
	}
	sort.Slice(rollupErrors, func(i, j int) bool { return rollupErrors[i]["hour"] > rollupErrors[j]["hour"] })
	return map[string]interface{}{"rows": rows, "total": frontendFloat(totals[0]["total"]), "trend": trend, "releases": releases, "alerts": alerts, "capabilities": map[string]interface{}{"rawRetentionDays": 30, "hourlyRetentionDays": 180, "rawMaxHours": 720, "source": "hourly_baseline", "histogramRelativeError": 0.01, "histogramResolutionMs": 0.01, "clsResolution": 0.00001, "aggregation": "baseline_only", "aggregationIntervalSeconds": 10, "pendingHours": pending, "aggregationLagSeconds": nil, "rollupErrors": rollupErrors, "trendTruncated": trendTruncated, "releaseTruncated": releaseTruncated, "timeRange": "utc_hour_buckets"}}, nil
}

type frontendHistogram [][2]float64

func frontendHistogramQuantile(hist frontendHistogram, fraction, maximum float64, metric string) float64 {
	sort.Slice(hist, func(i, j int) bool { return hist[i][0] < hist[j][0] })
	total := 0.0
	for _, b := range hist {
		total += b[1]
	}
	cumulative := 0.0
	for _, b := range hist {
		cumulative += b[1]
		if cumulative >= math.Ceil(total*fraction) {
			scale := 1.0
			if metric == "CLS" {
				scale = 1000
			}
			if b[0] == 0 {
				return 0
			}
			return math.Min(maximum, (math.Pow(1.01, b[0])-1)/scale)
		}
	}
	return 0
}
func (s *FrontendObservabilityService) RebuildHour(ctx context.Context) error {
	pending, err := rds.Client.ZRangeWithScores(ctx, rediskey.FrontendDirtyKey, 0, 1023).Result()
	if err != nil || len(pending) == 0 {
		return err
	}
	retries, err := rds.Client.ZRangeWithScores(ctx, rediskey.FrontendRetryKey, 0, 1023).Result()
	if err != nil {
		return err
	}
	retryAt := map[string]float64{}
	for _, retry := range retries {
		retryAt[fmt.Sprint(retry.Member)] = retry.Score
	}
	for _, item := range pending {
		hourText := fmt.Sprint(item.Member)
		hour, parseErr := strconv.ParseInt(hourText, 10, 64)
		if parseErr != nil {
			return parseErr
		}
		if hour < time.Now().Unix()-30*86400 {
			pipe := rds.Client.Pipeline()
			pipe.ZRem(ctx, rediskey.FrontendDirtyKey, hourText)
			pipe.ZRem(ctx, rediskey.FrontendRetryKey, hourText)
			pipe.HSet(ctx, rediskey.FrontendRollupErrorsKey, hourText, "原始数据已超过30天，聚合缺失不可重建")
			_, err = pipe.Exec(ctx)
			if err != nil {
				return err
			}
			continue
		}
		if retryAt[hourText] > float64(time.Now().Unix()) {
			continue
		}
		err = s.rebuildHourSnapshot(ctx, hour, uint64(item.Score))
		pipe := rds.Client.Pipeline()
		if err != nil {
			message := err.Error()
			if len(message) > 256 {
				message = message[:256]
			}
			pipe.ZAdd(ctx, rediskey.FrontendRetryKey, &redis.Z{Score: float64(time.Now().Unix() + 60), Member: hourText})
			pipe.HSet(ctx, rediskey.FrontendRollupErrorsKey, hourText, message)
		} else {
			pipe.ZRem(ctx, rediskey.FrontendRetryKey, hourText)
			pipe.HDel(ctx, rediskey.FrontendRollupErrorsKey, hourText)
		}
		_, stateErr := pipe.Exec(ctx)
		if err != nil {
			return err
		}
		return stateErr
	}
	return nil
}
func (s *FrontendObservabilityService) rebuildHourSnapshot(ctx context.Context, hour int64, revision uint64) error {
	var err error
	if err != nil || hour%3600 != 0 || hour < 0 {
		return errors.New("性能聚合小时标记无效")
	}
	rows, err := s.query(ctx, "SELECT "+frontendDimensionSQL+","+frontendBucketSQL+" AS bucket,count() AS n,countIf(metric='http' AND (status=0 OR status>=400 OR JSONExtractString(payload,'attribution','phase')='error')) AS failures,max(value) AS maximum FROM mon_frontend_event FINAL WHERE occurred_at>=toDateTime(@hour,'UTC') AND occurred_at<toDateTime(@end,'UTC') AND sample_class='baseline' GROUP BY "+frontendDimensionSQL+",bucket LIMIT 100001", clickhouse.Named("hour", hour), clickhouse.Named("end", hour+3600))
	if err != nil {
		return err
	}
	if len(rows) > 100000 {
		return errors.New("性能聚合超过100000分桶")
	}
	groups := map[string]map[string]interface{}{}
	for _, row := range rows {
		parts := []string{}
		for _, f := range frontendDimensions {
			parts = append(parts, frontendString(row[f]))
		}
		key := strings.Join(parts, "\x00")
		group := groups[key]
		if group == nil {
			if len(groups) >= 10000 {
				return errors.New("性能聚合超过10000维度")
			}
			group = map[string]interface{}{"count": 0.0, "error_count": 0.0, "max": 0.0, "histogram": frontendHistogram{}}
			for _, f := range frontendDimensions {
				group[f] = row[f]
			}
			groups[key] = group
		}
		group["count"] = group["count"].(float64) + frontendFloat(row["n"])
		group["error_count"] = group["error_count"].(float64) + frontendFloat(row["failures"])
		group["max"] = math.Max(group["max"].(float64), frontendFloat(row["maximum"]))
		group["histogram"] = append(group["histogram"].(frontendHistogram), [2]float64{frontendFloat(row["bucket"]), frontendFloat(row["n"])})
	}
	output := []map[string]interface{}{}
	for _, g := range groups {
		bins := g["histogram"].(frontendHistogram)
		sort.Slice(bins, func(i, j int) bool { return bins[i][0] < bins[j][0] })
		output = append(output, g)
	}
	payload, err := json.Marshal(output)
	if err != nil {
		return err
	}
	if len(payload) > 16*1024*1024 {
		return errors.New("性能小时快照超过16MiB")
	}
	db, err := s.connection()
	if err != nil {
		return err
	}
	writeCtx, cancel := context.WithTimeout(ctx, 8*time.Second)
	defer cancel()
	if len(output) > 0 {
		values := []string{}
		args := []interface{}{}
		for _, g := range output {
			bins := g["histogram"].(frontendHistogram)
			buckets := []uint32{}
			counts := []uint64{}
			for _, bin := range bins {
				buckets = append(buckets, uint32(bin[0]))
				counts = append(counts, uint64(bin[1]))
			}
			values = append(values, "(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)")
			args = append(args, time.Unix(hour, 0).UTC(), revision)
			for _, f := range frontendDimensions {
				args = append(args, g[f])
			}
			args = append(args, uint64(g["count"].(float64)), uint64(g["error_count"].(float64)), g["max"], buckets, counts)
		}
		if _, err = db.ExecContext(writeCtx, "INSERT INTO mon_frontend_hourly (hour,revision,"+frontendDimensionSQL+",count,error_count,maximum,buckets,counts) VALUES "+strings.Join(values, ","), args...); err != nil {
			return err
		}
	}
	if _, err = db.ExecContext(writeCtx, "INSERT INTO mon_frontend_hour_commit (hour,revision) VALUES (?,?)", time.Unix(hour, 0).UTC(), revision); err != nil {
		return err
	}
	return rds.Client.Eval(ctx, frontendCleanDirty, []string{rediskey.FrontendDirtyKey}, strconv.FormatInt(hour, 10), revision).Err()
}

type FrontendAlertRow struct {
	PageSize    int     `json:"pageSize"`
	Project     string  `json:"project"`
	App         string  `json:"app"`
	Environment string  `json:"environment"`
	Route       string  `json:"route"`
	Action      string  `json:"action"`
	Metric      string  `json:"metric"`
	Count       float64 `json:"count"`
	P75         float64 `json:"p75"`
	Threshold   float64 `json:"threshold"`
	State       string  `json:"state"`
	Windows     int     `json:"windows"`
	WindowEnd   string  `json:"windowEnd"`
}

func (s *FrontendObservabilityService) Alerts(ctx context.Context, c FrontendConfig, q *FrontendQuery) ([]FrontendAlertRow, error) {
	out := []FrontendAlertRow{}
	if !c.Enabled || !c.Alerts.Enabled {
		return out, nil
	}
	window := int64(c.Alerts.WindowMinutes * 60)
	end := time.Now().Unix() / window * window
	args := []interface{}{clickhouse.Named("start", end-int64(c.Alerts.ConsecutiveWindows)*window), clickhouse.Named("end", end), clickhouse.Named("window", window)}
	where := "environment='production'"
	if q != nil {
		where = frontendFilters(*q, &args)
	}
	rows, err := s.query(ctx, "SELECT project,app,environment,route,action,metric,page_size,intDiv(toUnixTimestamp(occurred_at),@window)*@window AS window,"+frontendBucketSQL+" AS bucket,count() AS n,max(value) AS maximum FROM mon_frontend_event FINAL WHERE sample_class='baseline' AND occurred_at>=toDateTime(@start,'UTC') AND occurred_at<toDateTime(@end,'UTC') AND "+where+" GROUP BY project,app,environment,route,action,metric,page_size,window,bucket LIMIT 100001", args...)
	if err != nil {
		return nil, err
	}
	if len(rows) > 100000 {
		return nil, errors.New("性能告警维度超过上限")
	}
	type bucket struct {
		hist       frontendHistogram
		max, count float64
	}
	type group struct {
		row     FrontendAlertRow
		windows map[int64]*bucket
	}
	groups := map[string]*group{}
	enabled := map[string]bool{}
	for _, p := range c.Projects {
		enabled[p.ID] = p.Enabled
	}
	for _, r := range rows {
		metric := frontendString(r["metric"])
		threshold, ok := c.Alerts.Thresholds[metric]
		if !ok || !enabled[frontendString(r["project"])] {
			continue
		}
		parts := []string{}
		for _, f := range []string{"project", "app", "environment", "route", "action", "metric", "page_size"} {
			parts = append(parts, frontendString(r[f]))
		}
		key := strings.Join(parts, "\x00")
		g := groups[key]
		if g == nil {
			g = &group{row: FrontendAlertRow{Project: parts[0], App: parts[1], Environment: parts[2], Route: parts[3], Action: parts[4], Metric: parts[5], PageSize: int(frontendFloat(r["page_size"])), Threshold: threshold, Windows: c.Alerts.ConsecutiveWindows, WindowEnd: time.Unix(end, 0).UTC().Format(time.RFC3339)}, windows: map[int64]*bucket{}}
			groups[key] = g
		}
		w := int64(frontendFloat(r["window"]))
		b := g.windows[w]
		if b == nil {
			b = &bucket{}
			g.windows[w] = b
		}
		b.hist = append(b.hist, [2]float64{frontendFloat(r["bucket"]), frontendFloat(r["n"])})
		b.count += frontendFloat(r["n"])
		b.max = math.Max(b.max, frontendFloat(r["maximum"]))
	}
	for _, g := range groups {
		if len(g.windows) != c.Alerts.ConsecutiveWindows {
			continue
		}
		healthy, breach := true, true
		for _, b := range g.windows {
			if b.count < float64(c.Alerts.MinSamples) {
				healthy = false
				breach = false
				break
			}
			p := frontendHistogramQuantile(b.hist, 0.75, b.max, g.row.Metric)
			healthy = healthy && p <= g.row.Threshold
			breach = breach && p > g.row.Threshold
			g.row.P75 = math.Max(g.row.P75, p)
			g.row.Count += b.count
		}
		if !healthy && !breach {
			continue
		}
		g.row.State = "healthy"
		if breach {
			g.row.State = "breach"
		}
		out = append(out, g.row)
	}
	sort.Slice(out, func(i, j int) bool {
		return out[i].Project+out[i].Route+out[i].Metric < out[j].Project+out[j].Route+out[j].Metric
	})
	return out, nil
}
func frontendAlertRound(c FrontendConfig) string {
	names := []string{}
	for k := range c.Alerts.Thresholds {
		names = append(names, k)
	}
	sort.Strings(names)
	thresholds := []string{}
	for _, k := range names {
		thresholds = append(thresholds, k+"="+strconv.FormatFloat(c.Alerts.Thresholds[k], 'f', -1, 64))
	}
	projects := []string{}
	for _, p := range c.Projects {
		if p.Enabled {
			projects = append(projects, p.ID)
		}
	}
	sort.Strings(projects)
	text := fmt.Sprintf("%t;%d;%d;%d;%s;%s", c.Alerts.Enabled, c.Alerts.WindowMinutes, c.Alerts.MinSamples, c.Alerts.ConsecutiveWindows, strings.Join(thresholds, ","), strings.Join(projects, ","))
	hash := sha256.Sum256([]byte(text))
	return hex.EncodeToString(hash[:]) + ":" + strconv.FormatInt(time.Now().Unix()/int64(c.Alerts.WindowMinutes*60), 10)
}
func (s *FrontendObservabilityService) PublishAlerts(ctx context.Context) error {
	return s.publishAlerts(ctx, "")
}
func (s *FrontendObservabilityService) publishAlerts(ctx context.Context, lease string) error {
	c, err := s.GetConfig(ctx, false)
	if err != nil {
		return err
	}
	if !c.Enabled || !c.Alerts.Enabled {
		return nil
	}
	stateRound := frontendAlertRound(c)
	revision, err := rds.Client.Get(ctx, rediskey.FrontendRevisionKey).Result()
	if err != nil && err != redis.Nil {
		return err
	}
	if revision == "" {
		revision = "0"
	}
	round := stateRound + ":" + revision
	last, err := rds.Client.Get(ctx, rediskey.FrontendAlertRoundKey).Result()
	if err != nil && err != redis.Nil {
		return err
	}
	if last == round {
		return nil
	}
	rows, err := s.Alerts(ctx, c, nil)
	if err != nil {
		return err
	}
	if err = s.pruneAlertStates(ctx); err != nil {
		return err
	}
	for _, r := range rows {
		if lease != "" {
			owned, e := rds.Client.Eval(ctx, "if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('EXPIRE',KEYS[1],60) end return 0", []string{rediskey.FrontendLeaseKey}, lease).Int()
			if e != nil {
				return e
			}
			if owned != 1 {
				return errors.New("性能维护租约已失效")
			}
		}
		hash := sha256.Sum256([]byte(strings.Join([]string{r.Project, r.App, r.Environment, r.Route, r.Action, r.Metric, strconv.Itoa(r.PageSize)}, "\x00")))
		key := hex.EncodeToString(hash[:])[:32]
		statePrefix := stateRound + ":" + r.State + ":"
		stateValue := statePrefix + strconv.FormatInt(time.Now().Unix(), 10)
		previous, e := rds.Client.HGet(ctx, rediskey.FrontendAlertStatesKey, key).Result()
		if e != nil && e != redis.Nil {
			return e
		}
		if strings.HasPrefix(previous, statePrefix) {
			continue
		}
		if previous == "" {
			size, sizeErr := rds.Client.HLen(ctx, rediskey.FrontendAlertStatesKey).Result()
			if sizeErr != nil {
				return sizeErr
			}
			if size >= 10000 {
				if err = s.pruneAlertStates(ctx); err != nil {
					return err
				}
			}
		}
		if err = s.saveAlertState(ctx, key, r); err != nil {
			return err
		}
		if err = rds.Client.HSet(ctx, rediskey.FrontendAlertStatesKey, key, stateValue).Err(); err != nil {
			return err
		}
		if err = rds.Client.Expire(ctx, rediskey.FrontendAlertStatesKey, 31*24*time.Hour).Err(); err != nil {
			return err
		}
	}
	if lease != "" {
		return rds.Client.Eval(ctx, "if redis.call('GET',KEYS[1])==ARGV[1] then redis.call('SET',KEYS[2],ARGV[2],'EX',86400);return 1 end return 0", []string{rediskey.FrontendLeaseKey, rediskey.FrontendAlertRoundKey}, lease, round).Err()
	}
	return rds.Client.Set(ctx, rediskey.FrontendAlertRoundKey, round, 24*time.Hour).Err()
}
func (s *FrontendObservabilityService) Maintain(ctx context.Context) error {
	token := uuid.NewString()
	ok, err := rds.Client.SetNX(ctx, rediskey.FrontendLeaseKey, token, 60*time.Second).Result()
	if err != nil || !ok {
		return err
	}
	defer func() {
		releaseCtx, cancel := context.WithTimeout(context.Background(), 2*time.Second)
		defer cancel()
		if e := rds.Client.Eval(releaseCtx, frontendRelease, []string{rediskey.FrontendLeaseKey}, token).Err(); e != nil {
			logger.L.Errorf("[FrontendObservability] release: %v", e)
		}
	}()
	ctx, cancel := context.WithTimeout(ctx, 45*time.Second)
	defer cancel()
	if err = s.RebuildHour(ctx); err != nil {
		logger.L.Errorf("[FrontendObservability] rollup: %v", err)
	}
	if err = s.publishAlerts(ctx, token); err != nil {
		return err
	}
	if err = s.cleanupSnapshots(ctx); err != nil {
		logger.L.Errorf("[FrontendObservability] snapshot cleanup: %v", err)
	}
	return nil
}

// Only obsolete revisions below a committed revision can be deleted. New in-flight
// revisions remain safe even if a lease expires. One bounded mutation per UTC hour.
func (s *FrontendObservabilityService) cleanupSnapshots(ctx context.Context) error {
	round := strconv.FormatInt(time.Now().Unix()/3600, 10)
	previous, err := rds.Client.Get(ctx, rediskey.FrontendCleanupRoundKey).Result()
	if err != nil && err != redis.Nil {
		return err
	}
	if previous == round {
		return nil
	}
	if err = rds.Client.Set(ctx, rediskey.FrontendCleanupRoundKey, round, 48*time.Hour).Err(); err != nil {
		return err
	}
	now := time.Now().Unix() / 3600 * 3600
	rollupErrors, err := rds.Client.HGetAll(ctx, rediskey.FrontendRollupErrorsKey).Result()
	if err != nil {
		return err
	}
	for hour := range rollupErrors {
		stamp, _ := strconv.ParseInt(hour, 10, 64)
		if stamp < now-31*86400 {
			if err = rds.Client.HDel(ctx, rediskey.FrontendRollupErrorsKey, hour).Err(); err != nil {
				return err
			}
		}
	}
	if err = s.pruneAlertStates(ctx); err != nil {
		return err
	}
	rows, err := s.query(ctx, "SELECT h.hour AS bucketHour,c.revision AS committedRevision FROM mon_frontend_hourly AS h INNER JOIN (SELECT hour,revision FROM mon_frontend_hour_commit FINAL) AS c ON h.hour=c.hour WHERE h.hour<toDateTime(@end,'UTC') AND h.hour>=toDateTime(@start,'UTC') AND h.revision<c.revision GROUP BY h.hour,c.revision ORDER BY h.hour DESC LIMIT 24", clickhouse.Named("end", now), clickhouse.Named("start", now-30*86400))
	if err != nil {
		return err
	}
	if len(rows) == 0 {
		return nil
	}
	conditions := []string{}
	args := []interface{}{}
	for i, row := range rows {
		h := fmt.Sprintf("h%d", i)
		v := fmt.Sprintf("v%d", i)
		conditions = append(conditions, "(hour=@"+h+" AND revision<@"+v+")")
		args = append(args, clickhouse.Named(h, row["bucketHour"]), clickhouse.Named(v, uint64(frontendFloat(row["committedRevision"]))))
	}
	db, err := s.connection()
	if err != nil {
		return err
	}
	ctx, cancel := context.WithTimeout(ctx, 8*time.Second)
	defer cancel()
	_, err = db.ExecContext(ctx, "DELETE FROM mon_frontend_hourly WHERE "+strings.Join(conditions, " OR ")+" SETTINGS lightweight_deletes_sync=0", args...)
	return err
}
func (s *FrontendObservabilityService) pruneAlertStates(ctx context.Context) error {
	var expired []frontendAlertState
	if err := s.DB.WithContext(ctx).Select("id").Where("state = ? AND updated_at < ?", "healthy", time.Now().UTC().Add(-30*24*time.Hour)).Order("updated_at, id").Limit(1000).Find(&expired).Error; err != nil {
		return err
	}
	if len(expired) > 0 {
		ids := make([]string, 0, len(expired))
		for _, row := range expired {
			ids = append(ids, row.ID)
		}
		if err := s.DB.WithContext(ctx).Where("id IN ? AND state = ? AND updated_at < ?", ids, "healthy", time.Now().UTC().Add(-30*24*time.Hour)).Delete(&frontendAlertState{}).Error; err != nil {
			return err
		}
	}
	states, err := rds.Client.HGetAll(ctx, rediskey.FrontendAlertStatesKey).Result()
	if err != nil {
		return err
	}
	type item struct {
		key   string
		stamp int64
	}
	ordered := []item{}
	remove := []string{}
	for key, value := range states {
		parts := strings.Split(value, ":")
		stamp, _ := strconv.ParseInt(parts[len(parts)-1], 10, 64)
		if stamp < time.Now().Unix()-31*86400 {
			remove = append(remove, key)
		} else {
			ordered = append(ordered, item{key, stamp})
		}
	}
	if len(ordered) >= 10000 {
		sort.Slice(ordered, func(i, j int) bool { return ordered[i].stamp < ordered[j].stamp })
		for _, old := range ordered[:len(ordered)-9000] {
			remove = append(remove, old.key)
		}
	}
	if len(remove) > 0 {
		return rds.Client.HDel(ctx, rediskey.FrontendAlertStatesKey, remove...).Err()
	}
	return nil
}
func (s *FrontendObservabilityService) Start() {
	ctx, cancel := context.WithCancel(context.Background())
	s.cancel = cancel
	s.done = make(chan struct{})
	go func() {
		defer close(s.done)
		ticker := time.NewTicker(10 * time.Second)
		defer ticker.Stop()
		for {
			select {
			case <-ctx.Done():
				return
			case <-ticker.C:
				if err := s.Maintain(ctx); err != nil && ctx.Err() == nil {
					logger.L.Errorf("[FrontendObservability] maintain: %v", err)
				}
			}
		}
	}()
}
func (s *FrontendObservabilityService) Shutdown() {
	if s.cancel != nil {
		s.cancel()
		<-s.done
	}
}

type frontendAlertState struct {
	ID        string    `gorm:"column:id;primaryKey;size:32"`
	State     string    `gorm:"column:state;size:16;not null"`
	Payload   string    `gorm:"column:payload;type:json;not null"`
	UpdatedAt time.Time `gorm:"column:updated_at;type:datetime;not null"`
}

func (frontendAlertState) TableName() string { return "mon_frontend_alert" }
func (s *FrontendObservabilityService) saveAlertState(ctx context.Context, key string, row FrontendAlertRow) error {
	payload, err := json.Marshal(row)
	if err != nil {
		return err
	}
	state := frontendAlertState{ID: key, State: row.State, Payload: string(payload), UpdatedAt: time.Now().UTC()}
	if row.State == "healthy" {
		return s.DB.WithContext(ctx).Model(&frontendAlertState{}).Where("id = ?", key).Updates(map[string]interface{}{"state": row.State, "payload": string(payload), "updated_at": state.UpdatedAt}).Error
	}
	return s.DB.WithContext(ctx).Clauses(clause.OnConflict{Columns: []clause.Column{{Name: "id"}}, DoUpdates: clause.AssignmentColumns([]string{"state", "payload", "updated_at"})}).Create(&state).Error
}
func (h *FrontendObservabilityHandler) AlertHistory(c *gin.Context) {
	q, err := frontendParseQuery(c)
	if err != nil {
		response.ValidationFailed(c, "告警筛选无效")
		return
	}
	query := h.Service.DB.WithContext(c.Request.Context()).Model(&frontendAlertState{})
	for _, item := range []struct{ k, v string }{{"project", q.Project}, {"app", q.App}, {"environment", q.Environment}} {
		if item.v != "" {
			query = query.Where("JSON_UNQUOTE(JSON_EXTRACT(payload, ?)) = ?", "$."+item.k, item.v)
		}
	}
	state := c.Query("state")
	if state != "" {
		if state != "breach" && state != "healthy" {
			response.ValidationFailed(c, "告警状态无效")
			return
		}
		query = query.Where("state = ?", state)
	}
	var total int64
	var rows []frontendAlertState
	if err = query.Count(&total).Error; err == nil {
		err = query.Order("updated_at DESC, id ASC").Offset((q.Page - 1) * q.Limit).Limit(q.Limit).Find(&rows).Error
	}
	if err != nil {
		h.failure(c, err)
		return
	}
	output := make([]map[string]interface{}, 0, len(rows))
	for _, row := range rows {
		var data map[string]interface{}
		if err = json.Unmarshal([]byte(row.Payload), &data); err != nil {
			h.failure(c, err)
			return
		}
		data["id"] = row.ID
		data["updatedAt"] = row.UpdatedAt.UTC().Format(time.RFC3339)
		output = append(output, data)
	}
	response.Ok(c, gin.H{"rows": output, "total": total})
}
func RegisterFrontendRoutes(api, auth *gin.RouterGroup, db *gorm.DB, ch *sql.DB) func() {
	s := NewFrontendObservabilityService(db, ch)
	frontendCORSService = s
	middleware.FrontendTelemetryCORS = FrontendCORS
	h := &FrontendObservabilityHandler{Service: s}
	api.POST("/monitor/frontend/events", middleware.Public(), middleware.Throttle(120, 60), h.Ingest)
	group := auth.Group("/monitor/frontend", tenant.TenantIgnore(), tenant.PlatformAdminGuard())
	list := middleware.RequiresPermissions([]string{"monitor:frontend:list"}, "OR")
	group.GET("/config", list, h.GetConfig)
	group.GET("/summary", list, h.Summary)
	group.GET("/events", list, h.Events)
	group.GET("/alerts", list, h.AlertHistory)
	group.PUT("/config", middleware.RequiresPermissions([]string{"monitor:frontend:edit"}, "OR"), middleware.OperationLog(db, "前端性能监控", "3"), h.SaveConfig)
	if !config.C.App.DisableCron {
		s.Start()
	}
	return s.Shutdown
}
