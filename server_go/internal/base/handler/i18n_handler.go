package handler

import (
	"github.com/gin-gonic/gin"

	"server_go/pkg/i18n"
	"server_go/pkg/response"
)

// I18nHandler 国际化文案接口（公开），对齐 NestJS I18nController（/system/i18n）
type I18nHandler struct{}

func NewI18nHandler() *I18nHandler { return &I18nHandler{} }

// Langs 支持的语言列表
func (h *I18nHandler) Langs(c *gin.Context) {
	response.Ok(c, i18n.SupportedLangs())
}

// Catalog 某语言的完整文案包，前端 i18n 拉取
func (h *I18nHandler) Catalog(c *gin.Context) {
	response.Ok(c, i18n.GetCatalog(c.Param("lang")))
}

// Translate 翻译单个 key（按本请求语言）
func (h *I18nHandler) Translate(c *gin.Context) {
	lang := i18n.ResolveLang(c.GetHeader("Accept-Language"))
	response.Ok(c, i18n.T(lang, c.Query("key"), nil))
}
