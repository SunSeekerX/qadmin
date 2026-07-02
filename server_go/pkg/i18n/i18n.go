package i18n

import (
	"os"
	"regexp"
	"strings"
)

// i18n 内核，与 NestJS server/src/common/i18n/i18n.ts 对齐
// Go 无 AsyncLocalStorage：lang 由请求中间件解析后存入 gin.Context，渲染在 handler 边界进行（见 BizError 延迟渲染）

// 三个开关对齐 env.ts：I18N_ENABLED=false 关闭协商固定默认语言；I18N_FORCE_LANG 强制锁定；I18N_DEFAULT_LANG 兜底语言
var (
	i18nEnabled   = os.Getenv("I18N_ENABLED") != "false"
	i18nDefaultLg = envOr("I18N_DEFAULT_LANG", "zh-CN")
	i18nForceLang = os.Getenv("I18N_FORCE_LANG")
)

var placeholderRe = regexp.MustCompile(`\{(\w+)\}`)

func envOr(key, fallback string) string {
	if v := os.Getenv(key); v != "" {
		return v
	}
	return fallback
}

// 默认/兜底语言：优先 env 配置，回退内置 DefaultLang
func defaultLang() string {
	if i18nDefaultLg != "" {
		return i18nDefaultLg
	}
	return DefaultLang
}

// Enabled 是否启用语言协商（false 时全程默认语言）
func Enabled() bool { return i18nEnabled }

// ForceLang 强制锁定语言（空表示不锁定）
func ForceLang() string { return i18nForceLang }

// T 翻译：按语言查目录，缺失回退默认语言、再回退内置默认、最后回退 key 本身；支持 {name} 占位
func T(lang, key string, args map[string]any) string {
	text, ok := catalogs[lang][key]
	if !ok {
		text, ok = catalogs[defaultLang()][key]
	}
	if !ok {
		text, ok = catalogs[DefaultLang][key]
	}
	if !ok {
		text = key
	}
	if args == nil {
		return text
	}
	return placeholderRe.ReplaceAllStringFunc(text, func(m string) string {
		name := m[1 : len(m)-1]
		if v, exists := args[name]; exists {
			return toStr(v)
		}
		return m
	})
}

// GetCatalog 取整个语言包（前端 i18n 拉取用）
func GetCatalog(lang string) map[string]string {
	if c, ok := catalogs[lang]; ok {
		return c
	}
	if c, ok := catalogs[defaultLang()]; ok {
		return c
	}
	return catalogs[DefaultLang]
}

// SupportedLangs 支持的语言列表
func SupportedLangs() []string {
	langs := make([]string, 0, len(catalogs))
	for lang := range catalogs {
		langs = append(langs, lang)
	}
	return langs
}

// ParseLang 解析 Accept-Language：取首个语言标签，精确命中优先，再按前缀宽松匹配，否则默认
func ParseLang(header string) string {
	first := strings.TrimSpace(strings.Split(header, ",")[0])
	if first == "" {
		return defaultLang()
	}
	if _, ok := catalogs[first]; ok {
		return first
	}
	prefix := strings.Split(first, "-")[0]
	for lang := range catalogs {
		if strings.HasPrefix(lang, prefix) {
			return lang
		}
	}
	return defaultLang()
}

// ResolveLang 综合 env 开关 + 请求头算出本请求语言（中间件用）
func ResolveLang(acceptLanguage string) string {
	if !i18nEnabled || i18nForceLang != "" {
		if i18nForceLang != "" {
			return i18nForceLang
		}
		return defaultLang()
	}
	return ParseLang(acceptLanguage)
}
