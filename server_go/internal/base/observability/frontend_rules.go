package observability

import (
	"encoding/json"
	"errors"
	"fmt"
	"math"
	"net/url"
	"regexp"
	"strings"
	"time"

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

