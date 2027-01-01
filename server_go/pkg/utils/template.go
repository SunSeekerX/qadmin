package utils

import (
	"fmt"
	"regexp"
)

var templatePlaceholderRe = regexp.MustCompile(`\{(\w+)\}`)

// RenderTemplate 替换模板中的 {key} 占位符，缺失键保留原占位符
func RenderTemplate(content string, params map[string]any) string {
	if params == nil {
		return content
	}
	return templatePlaceholderRe.ReplaceAllStringFunc(content, func(m string) string {
		key := m[1 : len(m)-1]
		if v, ok := params[key]; ok {
			if s, ok := v.(string); ok {
				return s
			}
			return fmt.Sprintf("%v", v)
		}
		return m
	})
}
