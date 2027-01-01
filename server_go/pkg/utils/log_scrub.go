package utils

import (
	"encoding/json"
	"net/url"
	"regexp"
	"strings"
	"unicode/utf8"
)

// 日志脱敏：按字段名 denylist 打码请求参数，防密码/第三方密钥写入操作日志、API 日志
// denylist 与 NestJS server/src/common/log_scrub.ts 逐字一致(跨端日志脱敏口径统一)，命中字段整值替换为掩码

var sensitiveFieldPattern = regexp.MustCompile(`(?i)pass|pwd|secret|token|apikey|accesskey|secretkey|privatekey|salt|credential|authorization`)

const scrubMask = "***"

// ScrubSensitiveJSON 解析 JSON 字节，递归打码命中 denylist 的字段后重新序列化；非 JSON 原样返回
func ScrubSensitiveJSON(raw []byte) []byte {
	if len(raw) == 0 {
		return raw
	}
	var data interface{}
	if err := json.Unmarshal(raw, &data); err != nil {
		return raw
	}
	out, err := json.Marshal(scrubValue(data))
	if err != nil {
		return raw
	}
	return out
}

// ScrubQueryString 解析查询串，打码命中 denylist 的参数后重新编码；解析失败原样返回
func ScrubQueryString(rawQuery string) string {
	if rawQuery == "" {
		return rawQuery
	}
	values, err := url.ParseQuery(rawQuery)
	if err != nil {
		return rawQuery
	}
	for key := range values {
		if sensitiveFieldPattern.MatchString(key) {
			values.Set(key, scrubMask)
		}
	}
	return values.Encode()
}

func scrubValue(v interface{}) interface{} {
	switch val := v.(type) {
	case map[string]interface{}:
		for key, item := range val {
			if sensitiveFieldPattern.MatchString(key) {
				val[key] = scrubMask
			} else {
				val[key] = scrubValue(item)
			}
		}
		return val
	case []interface{}:
		for i, item := range val {
			val[i] = scrubValue(item)
		}
		return val
	default:
		return v
	}
}

// IsMaskedOrEmpty 判断是否为掩码占位（全 '*'）或空串（编辑配置时不覆盖真实密钥）
func IsMaskedOrEmpty(s string) bool {
	return s == "" || strings.Trim(s, "*") == ""
}

// Truncate 按 UTF-8 安全字节/字符边界截断字符串（不劈断多字节字符，防止 MySQL utf8mb4 写入报错）
func Truncate(s string, maxBytes int) string {
	if maxBytes <= 0 {
		return ""
	}
	if len(s) <= maxBytes {
		return s
	}
	end := maxBytes
	for end > 0 && !utf8.RuneStart(s[end]) {
		end--
	}
	return s[:end]
}

// TruncateWithEllipsis UTF-8 安全截断并在超长时追加 "..."
func TruncateWithEllipsis(s string, maxBytes int) string {
	if len(s) <= maxBytes {
		return s
	}
	return Truncate(s, maxBytes) + "..."
}
