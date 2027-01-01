package handler

import (
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/dto"
	"server_go/internal/base/middleware"
	basemodel "server_go/internal/base/model"
	svc "server_go/internal/base/service"
	"server_go/pkg/response"
)

// ========== ConfigHandler ==========

type ConfigHandler struct{ Svc *svc.ConfigService }

func NewConfigHandler(s *svc.ConfigService) *ConfigHandler { return &ConfigHandler{Svc: s} }

func (h *ConfigHandler) List(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	list, total, err := h.Svc.List(dto.ConfigListOpts{
		ConfigName: c.Query("configName"),
		ConfigKey:  c.Query("configKey"),
		ConfigType: c.Query("configType"),
		BeginTime:  c.Query("params[beginTime]"),
		EndTime:    c.Query("params[endTime]"),
		PageNum:    pageNum,
		PageSize:   pageSize,
	})
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.OkPage(c, list, total)
}

func (h *ConfigHandler) GetByKey(c *gin.Context) {
	val, err := h.Svc.GetByKey(c.Param("configKey"))
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, val)
}

// GetByID GET /system/config/:configId
func (h *ConfigHandler) GetByID(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("configId"))
	cfg, err := h.Svc.GetByID(id)
	if err != nil {
		response.Fail(c, "配置不存在")
		return
	}
	response.Ok(c, cfg)
}

// Create POST /system/config
func (h *ConfigHandler) Create(c *gin.Context) {
	var cfg basemodel.SysConfig
	if c.ShouldBindJSON(&cfg) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if cfg.ConfigName == "" || cfg.ConfigKey == "" || cfg.ConfigValue == "" {
		response.ValidationFailed(c, "参数名/参数键/参数值不能为空")
		return
	}
	if len(cfg.ConfigKey) > 100 || len(cfg.ConfigValue) > 500 {
		response.ValidationFailed(c, "字段长度超出限制")
		return
	}
	if cfg.ConfigType != "" && cfg.ConfigType != "Y" && cfg.ConfigType != "N" {
		response.ValidationFailed(c, "configType 只允许 Y/N")
		return
	}
	operator := middleware.GetUserName(c)
	cfg.CreateBy = operator
	cfg.UpdateBy = operator
	if err := h.Svc.Create(&cfg); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

// Update PUT /system/config
func (h *ConfigHandler) Update(c *gin.Context) {
	var cfg basemodel.SysConfig
	if c.ShouldBindJSON(&cfg) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	cfg.UpdateBy = middleware.GetUserName(c)
	if err := h.Svc.Update(&cfg); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// DeleteConfigs DELETE /system/config/:configIds
func (h *ConfigHandler) DeleteConfigs(c *gin.Context) {
	idsStr := getPathParam(c, configIDsParam, legacyConfigIDParam)
	var ids []int
	for _, s := range strings.Split(idsStr, ",") {
		id, _ := strconv.Atoi(s)
		if id > 0 {
			ids = append(ids, id)
		}
	}
	if err := h.Svc.DeleteConfigs(ids); err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

// RefreshConfigCache DELETE /system/config/refreshCache
// Go 自身读 DB 无缓存，但需清掉 NestJS 等后端的共享 Redis 参数缓存（qadmin:sys:config:*，对齐 NestJS refreshCache）
func (h *ConfigHandler) RefreshConfigCache(c *gin.Context) {
	h.Svc.RefreshCache()
	response.Ok(c)
}

func (h *ConfigHandler) Export(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultPostForm("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultPostForm("pageSize", "10000"))
	list, _, err := h.Svc.List(dto.ConfigListOpts{
		ConfigName: c.PostForm("configName"),
		ConfigKey:  c.PostForm("configKey"),
		ConfigType: c.PostForm("configType"),
		BeginTime:  c.PostForm("params[beginTime]"),
		EndTime:    c.PostForm("params[endTime]"),
		PageNum:    pageNum,
		PageSize:   pageSize,
	})
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	rows := make([]map[string]interface{}, 0, len(list))
	for _, item := range list {
		rows = append(rows, map[string]interface{}{
			"configId":    item.ConfigID,
			"configName":  item.ConfigName,
			"configKey":   item.ConfigKey,
			"configValue": item.ConfigValue,
			"configType":  item.ConfigType,
		})
	}
	content, err := writeExcelWorkbook([]excelColumn{
		{key: "configId", label: "参数主键"},
		{key: "configName", label: "参数名称"},
		{key: "configKey", label: "参数键名"},
		{key: "configValue", label: "参数键值"},
		{key: "configType", label: "系统内置"},
	}, rows)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	sendExcelFile(c, "config.xlsx", content)
}

