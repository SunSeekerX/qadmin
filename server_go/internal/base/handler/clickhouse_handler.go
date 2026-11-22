package handler

import (
	"github.com/gin-gonic/gin"
	"server_go/internal/base/service"
	"server_go/pkg/logger"
	"server_go/pkg/response"
)

type ClickHouseHandler struct{ Service *service.ClickHouseService }

func chReply(c *gin.Context, value any, err error) {
	if err != nil {
		logger.L.Warnw("[ClickHouse] 管理请求失败", "path", c.FullPath(), "error", err)
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, value)
}
func (h *ClickHouseHandler) Tables(c *gin.Context) {
	v, e := h.Service.GetTables(c.Request.Context())
	chReply(c, v, e)
}
func (h *ClickHouseHandler) Columns(c *gin.Context) {
	v, e := h.Service.GetColumns(c.Request.Context(), c.Param("tableName"))
	chReply(c, v, e)
}
func (h *ClickHouseHandler) Data(c *gin.Context) {
	var q service.ChDataQuery
	if err := c.ShouldBindQuery(&q); err != nil {
		response.ValidationFailed(c, "分页参数错误")
		return
	}
	v, e := h.Service.GetData(c.Request.Context(), c.Param("tableName"), q)
	chReply(c, v, e)
}
func (h *ClickHouseHandler) CreateSQL(c *gin.Context) {
	v, e := h.Service.GetCreateSQL(c.Request.Context(), c.Param("tableName"))
	chReply(c, v, e)
}
func (h *ClickHouseHandler) DdlContent(c *gin.Context) {
	v, e := h.Service.GetDdlContent()
	chReply(c, v, e)
}
func (h *ClickHouseHandler) Snapshot(c *gin.Context) {
	v, e := h.Service.GetSchemaSnapshot(c.Request.Context())
	chReply(c, v, e)
}
func (h *ClickHouseHandler) Diff(c *gin.Context) {
	v, e := h.Service.GetSchemaDiff(c.Request.Context())
	chReply(c, v, e)
}
func (h *ClickHouseHandler) Execute(c *gin.Context) {
	v, e := h.Service.ExecuteDDL(c.Request.Context())
	chReply(c, v, e)
}
