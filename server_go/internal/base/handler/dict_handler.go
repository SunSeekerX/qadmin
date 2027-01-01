package handler

import (
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/middleware"
	basemodel "server_go/internal/base/model"
	svc "server_go/internal/base/service"
	"server_go/pkg/response"
)

// ========== DictHandler ==========

type DictHandler struct{ Svc *svc.DictService }

func NewDictHandler(s *svc.DictService) *DictHandler { return &DictHandler{Svc: s} }

func (h *DictHandler) ListTypes(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	list, total, err := h.Svc.ListTypes(c.Query("dictName"), c.Query("dictType"), c.Query("status"), c.Query("params[beginTime]"), c.Query("params[endTime]"), pageNum, pageSize)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.OkPage(c, list, total)
}

func (h *DictHandler) ListDataByType(c *gin.Context) {
	dictType := c.Param("dictType")
	list, err := h.Svc.ListDataByType(dictType)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, list)
}

// GetTypeByID GET /system/dict/type/:typeId
func (h *DictHandler) GetTypeByID(c *gin.Context) {
	id, _ := strconv.Atoi(getPathParam(c, typeIDParam, legacyDictIDParam))
	dt, err := h.Svc.GetTypeByID(id)
	if err != nil {
		response.Fail(c, "字典类型不存在")
		return
	}
	response.Ok(c, dt)
}

// CreateType POST /system/dict/type
func (h *DictHandler) CreateType(c *gin.Context) {
	var dt basemodel.SysDictType
	if c.ShouldBindJSON(&dt) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if dt.DictName == "" || dt.DictType == "" {
		response.ValidationFailed(c, "字典名称/字典类型不能为空")
		return
	}
	if len(dt.DictType) > 100 {
		response.ValidationFailed(c, "字段长度超出限制")
		return
	}
	operator := middleware.GetUserName(c)
	dt.CreateBy = operator
	dt.UpdateBy = operator
	if err := h.Svc.CreateType(&dt); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

// UpdateType PUT /system/dict/type
func (h *DictHandler) UpdateType(c *gin.Context) {
	var dt basemodel.SysDictType
	if c.ShouldBindJSON(&dt) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	dt.UpdateBy = middleware.GetUserName(c)
	if err := h.Svc.UpdateType(&dt); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// DeleteTypes DELETE /system/dict/type/:typeIds
func (h *DictHandler) DeleteTypes(c *gin.Context) {
	idsStr := getPathParam(c, typeIDsParam, legacyDictIDParam)
	var ids []int
	for _, s := range strings.Split(idsStr, ",") {
		id, _ := strconv.Atoi(s)
		if id > 0 {
			ids = append(ids, id)
		}
	}
	if err := h.Svc.DeleteTypes(ids); err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

// OptionSelectTypes GET /system/dict/type/optionselect
func (h *DictHandler) OptionSelectTypes(c *gin.Context) {
	list, err := h.Svc.OptionSelectTypes()
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, list)
}

// RefreshDictCache DELETE /system/dict/type/refreshCache
// 手动全量清掉共享 Redis 字典缓存（qadmin:sys:dict:*，对齐 NestJS/Rust refreshCache）
func (h *DictHandler) RefreshDictCache(c *gin.Context) {
	if err := h.Svc.RefreshCache(); err != nil {
		response.Fail(c, "刷新失败")
		return
	}
	response.Ok(c)
}

// ListData GET /system/dict/data/list
func (h *DictHandler) ListData(c *gin.Context) {
	dictType := c.Query("dictType")
	if dictType == "" {
		response.ValidationFailed(c, "dictType 不能为空")
		return
	}
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	list, total, err := h.Svc.ListData(dictType, c.Query("dictLabel"), c.Query("status"), pageNum, pageSize)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.OkPage(c, list, total)
}

// GetDataByCode GET /system/dict/data/:dictCode
func (h *DictHandler) GetDataByCode(c *gin.Context) {
	code, _ := strconv.Atoi(getPathParam(c, legacyDictCodeParam, dictDatasParam))
	dd, err := h.Svc.GetDataByCode(code)
	if err != nil {
		response.FailStatus(c, 500, 500, "字典数据不存在")
		return
	}
	response.Ok(c, dd)
}

// CreateData POST /system/dict/data
func (h *DictHandler) CreateData(c *gin.Context) {
	var dd basemodel.SysDictData
	if c.ShouldBindJSON(&dd) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if dd.DictLabel == "" || dd.DictType == "" {
		response.ValidationFailed(c, "字典标签/字典类型不能为空")
		return
	}
	operator := middleware.GetUserName(c)
	dd.CreateBy = operator
	dd.UpdateBy = operator
	if err := h.Svc.CreateData(&dd); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

// UpdateData PUT /system/dict/data
func (h *DictHandler) UpdateData(c *gin.Context) {
	var dd basemodel.SysDictData
	if c.ShouldBindJSON(&dd) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	dd.UpdateBy = middleware.GetUserName(c)
	if err := h.Svc.UpdateData(&dd); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// DeleteData DELETE /system/dict/data/:dictDatas
func (h *DictHandler) DeleteData(c *gin.Context) {
	codesStr := getPathParam(c, dictDatasParam, legacyDictCodeParam)
	var codes []int
	for _, s := range strings.Split(codesStr, ",") {
		code, _ := strconv.Atoi(s)
		if code > 0 {
			codes = append(codes, code)
		}
	}
	if err := h.Svc.DeleteData(codes); err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

func (h *DictHandler) ExportTypes(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultPostForm("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultPostForm("pageSize", "10000"))
	list, _, err := h.Svc.ListTypes(c.PostForm("dictName"), c.PostForm("dictType"), c.PostForm("status"), c.PostForm("params[beginTime]"), c.PostForm("params[endTime]"), pageNum, pageSize)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	rows := make([]map[string]interface{}, 0, len(list))
	for _, item := range list {
		rows = append(rows, map[string]interface{}{
			"dictId":   item.DictID,
			"dictName": item.DictName,
			"dictType": item.DictType,
			"status":   item.Status,
		})
	}
	content, err := writeExcelWorkbook([]excelColumn{
		{key: "dictId", label: "字典编码"},
		{key: "dictName", label: "字典名称"},
		{key: "dictType", label: "字典类型"},
		{key: "status", label: "状态"},
	}, rows)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	sendExcelFile(c, "dict_type.xlsx", content)
}

func (h *DictHandler) ExportData(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultPostForm("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultPostForm("pageSize", "10000"))
	list, _, err := h.Svc.ListData(c.PostForm("dictType"), c.PostForm("dictLabel"), c.PostForm("status"), pageNum, pageSize)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	rows := make([]map[string]interface{}, 0, len(list))
	for _, item := range list {
		rows = append(rows, map[string]interface{}{
			"dictCode":  item.DictCode,
			"dictSort":  item.DictSort,
			"dictLabel": item.DictLabel,
			"dictValue": item.DictValue,
			"cssClass":  item.CSSClass,
			"listClass": item.ListClass,
			"status":    item.Status,
		})
	}
	content, err := writeExcelWorkbook([]excelColumn{
		{key: "dictCode", label: "字典编码"},
		{key: "dictSort", label: "字典排序"},
		{key: "dictLabel", label: "字典标签"},
		{key: "dictValue", label: "字典键值"},
		{key: "cssClass", label: "样式属性（其他样式扩展）"},
		{key: "listClass", label: "表格回显样式"},
		{key: "status", label: "状态"},
	}, rows)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	sendExcelFile(c, "dict_data.xlsx", content)
}

