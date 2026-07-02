package middleware

import (
	"github.com/gin-gonic/gin"

	"server_go/pkg/i18n"
)

// CtxLang 请求语言存入 gin.Context 的 key
const CtxLang = "lang"

// I18n 语言协商中间件，置于所有路由前：按 env 开关 + Accept-Language 算出本请求语言存入 context
// 对齐 NestJS I18nMiddleware（AsyncLocalStorage）；Go 无协程本地存储，改存 gin.Context
func I18n() gin.HandlerFunc {
	return func(c *gin.Context) {
		lang := i18n.ResolveLang(c.GetHeader("Accept-Language"))
		c.Set(CtxLang, lang)
		c.Next()
	}
}

// GetLang 从 context 取请求语言，缺失回退默认
func GetLang(c *gin.Context) string {
	if v, ok := c.Get(CtxLang); ok {
		if s, ok := v.(string); ok && s != "" {
			return s
		}
	}
	return i18n.ResolveLang("")
}
