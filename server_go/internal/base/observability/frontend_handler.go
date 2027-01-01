package observability

import (
	"database/sql"
	"encoding/json"
	"errors"
	"io"
	"mime"
	"net"
	"net/http"
	"strconv"
	"strings"
	"time"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/config"
	"server_go/internal/base/middleware"
	"server_go/internal/base/tenant"
	"server_go/pkg/logger"
	"server_go/pkg/response"
)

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
