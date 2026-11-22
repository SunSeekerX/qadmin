package sms

import (
	"bytes"
	"encoding/json"
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/internal/base/middleware"
	"server_go/internal/base/sms/model"
	"server_go/pkg/response"
)

// Handler 短信控制器，对齐 NestJS SmsController（/system/sms）
type Handler struct{ Svc *SmsService }

func NewHandler(svc *SmsService) *Handler { return &Handler{Svc: svc} }

func page(c *gin.Context) (int, int) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	if pageNum < 1 {
		pageNum = 1
	}
	return (pageNum - 1) * pageSize, pageSize
}

func ids(raw string) []int {
	var out []int
	for _, p := range strings.Split(raw, ",") {
		if n, err := strconv.Atoi(strings.TrimSpace(p)); err == nil {
			out = append(out, n)
		}
	}
	return out
}

// ========== 渠道 ==========

func (h *Handler) ChannelList(c *gin.Context) {
	skip, take := page(c)
	rows, total, err := h.Svc.ChannelList(c.Query("signature"), c.Query("status"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *Handler) ChannelEnabledList(c *gin.Context) {
	list, err := h.Svc.ChannelEnabledList()
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, list)
}

func (h *Handler) ChannelDetail(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	cli, err := h.Svc.FindChannelByID(id)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, cli)
}

func (h *Handler) AddChannel(c *gin.Context) {
	var m model.SmsChannel
	if c.ShouldBindJSON(&m) != nil || m.Code == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.AddChannel(&m, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

func (h *Handler) UpdateChannel(c *gin.Context) {
	var m model.SmsChannel
	if c.ShouldBindJSON(&m) != nil || m.ID == 0 {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.UpdateChannel(&m, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *Handler) DeleteChannel(c *gin.Context) {
	if err := h.Svc.DeleteChannel(ids(c.Param("ids"))); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// ========== 模板 ==========

func (h *Handler) TemplateList(c *gin.Context) {
	skip, take := page(c)
	rows, total, err := h.Svc.TemplateList(c.Query("code"), c.Query("status"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *Handler) TemplateDetail(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	t, err := h.Svc.FindTemplateByID(id)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, t)
}

func (h *Handler) AddTemplate(c *gin.Context) {
	var t model.SmsTemplate
	if c.ShouldBindJSON(&t) != nil || t.Code == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.AddTemplate(&t, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

func (h *Handler) UpdateTemplate(c *gin.Context) {
	var t model.SmsTemplate
	if c.ShouldBindJSON(&t) != nil || t.ID == 0 {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.UpdateTemplate(&t, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *Handler) DeleteTemplate(c *gin.Context) {
	if err := h.Svc.DeleteTemplate(ids(c.Param("ids"))); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// ========== 日志 / 发送 ==========

func (h *Handler) LogList(c *gin.Context) {
	skip, take := page(c)
	rows, total, err := h.Svc.LogList(c.Query("mobile"), c.Query("sendStatus"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *Handler) SendTest(c *gin.Context) {
	var raw map[string]json.RawMessage
	if c.ShouldBindJSON(&raw) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	var body SendTestReq
	if rawBody, ok := raw["mobile"]; ok {
		_ = json.Unmarshal(rawBody, &body.Mobile)
	}
	if rawBody, ok := raw["templateCode"]; ok {
		_ = json.Unmarshal(rawBody, &body.TemplateCode)
	}
	if body.Mobile == "" || body.TemplateCode == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	params, err := decodeOrderedParams(raw["params"])
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	result, err := h.Svc.SendSms(body.Mobile, body.TemplateCode, params)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, result)
}

func decodeOrderedParams(raw json.RawMessage) (map[string]any, error) {
	if len(raw) == 0 || string(raw) == "null" {
		return nil, nil
	}
	dec := json.NewDecoder(bytes.NewReader(raw))
	tok, err := dec.Token()
	if err != nil {
		return nil, err
	}
	if delim, ok := tok.(json.Delim); !ok || delim != '{' {
		return nil, nil
	}
	params := make(map[string]any)
	orderedKeys := make([]string, 0)
	for dec.More() {
		keyToken, err := dec.Token()
		if err != nil {
			return nil, err
		}
		key, ok := keyToken.(string)
		if !ok {
			return nil, nil
		}
		if key == "__orderedKeys" {
			var ignored any
			if err := dec.Decode(&ignored); err != nil {
				return nil, err
			}
			continue
		}
		var decoded any
		if err := dec.Decode(&decoded); err != nil {
			return nil, err
		}
		params[key] = decoded
		orderedKeys = append(orderedKeys, key)
	}
	if _, err := dec.Token(); err != nil {
		return nil, err
	}
	params["__orderedKeys"] = orderedKeys
	return params, nil
}

// RegisterRoutes 注册短信路由（auth 为已套 JWTAuth 的组）
func RegisterRoutes(auth *gin.RouterGroup, db *gorm.DB, perm func(string) gin.HandlerFunc) {
	h := NewHandler(NewSmsService(db))
	g := auth.Group("/system/sms")
	// 渠道
	g.GET("/channel/list", perm("system:sms-channel:query"), h.ChannelList)
	g.GET("/channel/enabled-list", h.ChannelEnabledList)
	g.GET("/channel/:id", perm("system:sms-channel:query"), h.ChannelDetail)
	g.POST("/channel", perm("system:sms-channel:add"), h.AddChannel)
	g.PUT("/channel", perm("system:sms-channel:edit"), h.UpdateChannel)
	g.DELETE("/channel/:ids", perm("system:sms-channel:remove"), h.DeleteChannel)
	// 模板
	g.GET("/template/list", perm("system:sms-template:query"), h.TemplateList)
	g.GET("/template/:id", perm("system:sms-template:query"), h.TemplateDetail)
	g.POST("/template", perm("system:sms-template:add"), h.AddTemplate)
	g.PUT("/template", perm("system:sms-template:edit"), h.UpdateTemplate)
	g.DELETE("/template/:ids", perm("system:sms-template:remove"), h.DeleteTemplate)
	// 日志 / 发送
	g.GET("/log/list", perm("system:sms-log:query"), h.LogList)
	g.POST("/send-test", perm("system:sms-template:edit"), h.SendTest)
}
