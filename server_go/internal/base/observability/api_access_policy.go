package observability

// API 访问分类纯函数, 逐函数对齐 NestJS server/src/common/api_access.ts

import (
	"fmt"
	"strings"
)

type apiAccessExemption struct {
	Method string `json:"method"`
	Path   string `json:"path"`
}

type apiAccessConfig struct {
	Enabled       bool                 `json:"enabled"`
	ThresholdMs   int64                `json:"thresholdMs"`
	IgnoreStreams bool                 `json:"ignoreStreams"`
	Exemptions    []apiAccessExemption `json:"exemptions"`
}

// apiAccessPolicy 已校验配置 + 预切分通配模式, 原子替换整体生效
type apiAccessPolicy struct {
	Config   apiAccessConfig
	patterns [][]string
}

const apiAccessMaxThreshold = 4294967295

var apiAccessMethods = []string{"GET", "POST", "PUT", "PATCH", "DELETE", "HEAD", "OPTIONS"}

func defaultAPIAccessConfig(enabled bool) apiAccessConfig {
	return apiAccessConfig{Enabled: enabled, ThresholdMs: 2000, IgnoreStreams: true, Exemptions: []apiAccessExemption{
		{Method: "GET", Path: "/monitor/diagnostics/cpu-profile"},
		{Method: "GET", Path: "/monitor/diag/cpu-profile"},
	}}
}

func isAPIAccessMethod(method string) bool {
	for _, item := range apiAccessMethods {
		if item == method {
			return true
		}
	}
	return false
}

func validateAPIAccessConfig(config apiAccessConfig) (apiAccessConfig, error) {
	if config.ThresholdMs < 1 || config.ThresholdMs > apiAccessMaxThreshold || config.Exemptions == nil || len(config.Exemptions) > 100 {
		return apiAccessConfig{}, fmt.Errorf("阈值须为 1 到 4294967295 毫秒,豁免规则最多 100 条")
	}
	exemptions := make([]apiAccessExemption, 0, len(config.Exemptions))
	for index, rule := range config.Exemptions {
		if (!isAPIAccessMethod(rule.Method) && rule.Method != "*") || !strings.HasPrefix(rule.Path, "/") || len(rule.Path) > 512 || strings.ContainsAny(rule.Path, "?\r\n\t ") {
			return apiAccessConfig{}, fmt.Errorf("第 %d 条豁免规则无效:请选择请求方法,路径须以 / 开头且不含参数或空格", index+1)
		}
		exemptions = append(exemptions, apiAccessExemption{Method: rule.Method, Path: apiAccessRoute(rule.Path)})
	}
	return apiAccessConfig{Enabled: config.Enabled, ThresholdMs: config.ThresholdMs, IgnoreStreams: config.IgnoreStreams, Exemptions: exemptions}, nil
}

func buildAPIAccessPolicy(input apiAccessConfig) (*apiAccessPolicy, error) {
	config, err := validateAPIAccessConfig(input)
	if err != nil {
		return nil, err
	}
	patterns := make([][]string, len(config.Exemptions))
	for index, rule := range config.Exemptions {
		patterns[index] = strings.Split(rule.Path, "*")
	}
	return &apiAccessPolicy{Config: config, patterns: patterns}, nil
}

func matchesAPIAccessPath(parts []string, path string) bool {
	if len(parts) == 1 {
		return path == parts[0]
	}
	first, last := parts[0], parts[len(parts)-1]
	if !strings.HasPrefix(path, first) || !strings.HasSuffix(path, last) {
		return false
	}
	position := len(first)
	end := len(path) - len(last)
	for _, part := range parts[1 : len(parts)-1] {
		if position > len(path) {
			return false
		}
		index := strings.Index(path[position:], part)
		if index < 0 || position+index+len(part) > end {
			return false
		}
		position += index + len(part)
	}
	return position <= end
}

// apiAccessPath 去掉 API 前缀与查询串; 候选前缀顺序对齐 Nest(配置前缀优先, 其次 /api-go /api-nest /api)
func apiAccessPath(value, prefix string) string {
	path := strings.SplitN(value, "?", 2)[0]
	configured := prefix
	if !strings.HasPrefix(configured, "/") {
		configured = "/" + configured
	}
	for _, candidate := range []string{configured, "/api-go", "/api-nest", "/api-rust", "/api"} {
		if candidate != "" && (path == candidate || strings.HasPrefix(path, candidate+"/")) {
			path = path[len(candidate):]
			break
		}
	}
	if path == "" {
		path = "/"
	}
	return capText(path, 512)
}

func apiAccessRoute(route string) string {
	parts := strings.Split(route, "/")
	for index, part := range parts {
		if strings.HasPrefix(part, ":") {
			parts[index] = ":id"
		}
	}
	return strings.Join(parts, "/")
}

func apiAccessMatchedRoute(route string) string {
	parts := strings.Split(apiAccessRoute(route), "/")
	for index, part := range parts {
		if strings.HasPrefix(part, "*") {
			parts[index] = "*"
		}
	}
	return strings.Join(parts, "/")
}

func (policy *apiAccessPolicy) classify(method, path, route string, duration int64, stream bool) (bool, string) {
	if policy.Config.IgnoreStreams && stream {
		return false, "stream"
	}
	for index, rule := range policy.Config.Exemptions {
		if (rule.Method == "*" || rule.Method == method) && (matchesAPIAccessPath(policy.patterns[index], path) || matchesAPIAccessPath(policy.patterns[index], route)) {
			return false, rule.Method + " " + rule.Path
		}
	}
	return policy.Config.Enabled && duration >= policy.Config.ThresholdMs, ""
}
