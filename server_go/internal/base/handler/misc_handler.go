package handler

import (
	"context"
	"strconv"
	"strings"
	"time"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/internal/base/dto"
	"server_go/internal/base/middleware"
	basemodel "server_go/internal/base/model"
	"server_go/internal/base/rediskey"
	svc "server_go/internal/base/service"
	"server_go/internal/base/tenant"
	rds "server_go/pkg/redis"
	"server_go/pkg/response"
	"server_go/pkg/types"
	"server_go/pkg/utils"
)

// scanDelKeys SCAN 匹配并批量删除（禁用 KEYS，对齐项目规范）。用于跨后端共享缓存失效
func scanDelKeys(pattern string) {
	ctx := context.Background()
	var cursor uint64
	for {
		keys, next, err := rds.Client.Scan(ctx, cursor, pattern, 100).Result()
		if err != nil {
			return
		}
		if len(keys) > 0 {
			rds.Client.Del(ctx, keys...)
		}
		cursor = next
		if cursor == 0 {
			return
		}
	}
}

const (
	typeIDParam         = "typeId"
	typeIDsParam        = "typeIds"
	dictDatasParam      = "dictDatas"
	configIDsParam      = "configIds"
	postIDsParam        = "postIds"
	noticeIDsParam      = "noticeIds"
	legacyDictIDParam   = "dictId"
	legacyDictCodeParam = "dictCode"
	legacyConfigIDParam = "configId"
	legacyPostIDParam   = "postId"
	legacyNoticeIDParam = "noticeId"
)

func getPathParam(c *gin.Context, keys ...string) string {
	for _, key := range keys {
		value := c.Param(key)
		if value != "" {
			return value
		}
	}
	return ""
}

// ========== DeptHandler ==========

type DeptHandler struct{ Svc *svc.DeptService }

func NewDeptHandler(s *svc.DeptService) *DeptHandler { return &DeptHandler{Svc: s} }

func (h *DeptHandler) List(c *gin.Context) {
	var tenantFilter *int
	if tid, ok := tenant.TenantIDForWrite(c); ok {
		tenantFilter = &tid
	}
	list, err := h.Svc.List(c.Query("deptName"), c.Query("status"), tenantFilter)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	if list == nil {
		list = []map[string]interface{}{}
	}
	response.Ok(c, list)
}

func (h *DeptHandler) GetByID(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("deptId"))
	dept, err := h.Svc.GetByID(id, tenant.TenantFilter(c))
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, dept)
}

func (h *DeptHandler) Create(c *gin.Context) {
	var req dto.CreateDeptReq
	if c.ShouldBindJSON(&req) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if req.DeptName == "" {
		response.ValidationFailed(c, "部门名称不能为空")
		return
	}
	if len(req.DeptName) > 30 {
		response.ValidationFailed(c, "字段长度超出限制")
		return
	}
	operator := middleware.GetUserName(c)
	if err := h.Svc.AddOrUpdate(req.ParentId, 0, req.DeptName, req.Leader, req.Phone, req.Email, req.Status, operator, operator, req.OrderNum, tenant.TenantFilter(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

func (h *DeptHandler) Update(c *gin.Context) {
	var req dto.UpdateDeptReq
	if c.ShouldBindJSON(&req) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.AddOrUpdate(req.ParentId, req.DeptId, req.DeptName, req.Leader, req.Phone, req.Email, req.Status, "", middleware.GetUserName(c), req.OrderNum, tenant.TenantFilter(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *DeptHandler) Delete(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("deptId"))
	childs, err := h.Svc.FindChildsByParentID(id)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	if len(childs) != 0 {
		response.Fail(c, "该部门下还存在其他部门，无法删除")
		return
	}
	if err := h.Svc.Delete(id, middleware.GetUserName(c), tenant.TenantFilter(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// Treeselect GET /system/dept/treeselect
func (h *DeptHandler) Treeselect(c *gin.Context) {
	dataScope, _ := c.Get(middleware.CtxDataScope)
	dataScopeStr, _ := dataScope.(string)
	tree, err := h.Svc.DeptTreeselectFiltered(dataScopeStr)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	if tree == nil {
		tree = []*svc.TreeNode{}
	}
	response.Ok(c, tree)
}

// ListExclude GET /system/dept/list/exclude/:deptId
func (h *DeptHandler) ListExclude(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("deptId"))
	depts, err := h.Svc.ListExclude(id)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, depts)
}

// DeptTreeByRole GET /system/role/deptTree/:roleId (注册在 role 路由组下)
func (h *DeptHandler) DeptTreeByRole(c *gin.Context) {
	roleID, _ := strconv.Atoi(c.Param("roleId"))
	data, err := h.Svc.DeptTreeByRoleID(roleID)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, data)
}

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
	if err := h.Svc.AdvanceDictVersion(); err != nil {
		response.Fail(c, "刷新失败")
		return
	}
	scanDelKeys(rediskey.SysDictPattern)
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
	scanDelKeys(rediskey.SysConfigPattern)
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

// ========== PostHandler ==========

type PostHandler struct{ DB *gorm.DB }

func NewPostHandler(db *gorm.DB) *PostHandler { return &PostHandler{DB: db} }

func (h *PostHandler) List(c *gin.Context) {
	var list []basemodel.SysPost
	var total int64
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	q := tenant.ApplyTenant(c, h.DB.Model(&basemodel.SysPost{}))
	if name := c.Query("postName"); name != "" {
		q = q.Where("post_name LIKE ?", "%"+name+"%")
	}
	if postCode := c.Query("postCode"); postCode != "" {
		q = q.Where("post_code LIKE ?", "%"+postCode+"%")
	}
	if status := c.Query("status"); status != "" {
		q = q.Where("status = ?", status)
	}
	if err := q.Count(&total).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	// 对齐 NestJS: order postSort ASC, createTime ASC
	if err := q.Order("post_sort ASC, create_time ASC").Offset((pageNum - 1) * pageSize).Limit(pageSize).Find(&list).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	// 对齐 NestJS: 只返回这几个字段
	rows := make([]map[string]interface{}, 0, len(list))
	for _, p := range list {
		rows = append(rows, map[string]interface{}{
			"postId":     p.PostID,
			"postCode":   p.PostCode,
			"postName":   p.PostName,
			"postSort":   p.PostSort,
			"status":     p.Status,
			"createTime": p.CreateTime,
			"createBy":   p.CreateBy,
			"remark":     p.Remark,
		})
	}
	response.OkPage(c, rows, total)
}

func (h *PostHandler) Create(c *gin.Context) {
	var post basemodel.SysPost
	if c.ShouldBindJSON(&post) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if post.PostName == "" || post.PostCode == "" {
		response.ValidationFailed(c, "岗位名称/岗位编码不能为空")
		return
	}
	if len(post.PostName) > 50 || len(post.PostCode) > 64 {
		response.ValidationFailed(c, "字段长度超出限制")
		return
	}
	// XSS 防御：拒绝含 <script 标签的输入
	if strings.Contains(strings.ToLower(post.PostName), "<script") {
		response.ValidationFailed(c, "字段包含非法字符")
		return
	}
	// 岗位编码租户内唯一校验（对齐 NestJS PostController.add findByPostCode）
	var dup int64
	if err := tenant.ApplyTenant(c, h.DB.Model(&basemodel.SysPost{})).Where("post_code = ?", post.PostCode).Count(&dup).Error; err != nil {
		response.Fail(c, "创建失败")
		return
	}
	if dup > 0 {
		response.Fail(c, "岗位编码已存在，请更换")
		return
	}
	operator := middleware.GetUserName(c)
	post.CreateBy = operator
	post.UpdateBy = operator
	if tid, ok := tenant.TenantIDForWrite(c); ok {
		post.TenantID = tid
	}
	now := time.Now().UTC()
	post.CreateTime = types.FlexTime{Time: now}
	post.UpdateTime = types.FlexTime{Time: now}
	if err := h.DB.Create(&post).Error; err != nil {
		response.Fail(c, "创建失败")
		return
	}
	response.Created(c)
}

func (h *PostHandler) Update(c *gin.Context) {
	var post basemodel.SysPost
	if c.ShouldBindJSON(&post) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	post.UpdateBy = middleware.GetUserName(c)
	// 租户过滤防跨租户改（对齐 NestJS addOrUpdate findById 校验）
	if err := tenant.ApplyTenant(c, h.DB.Model(&basemodel.SysPost{})).Where("post_id = ?", post.PostID).Updates(map[string]interface{}{
		"post_code":   post.PostCode,
		"post_name":   post.PostName,
		"post_sort":   post.PostSort,
		"status":      post.Status,
		"remark":      post.Remark,
		"update_by":   post.UpdateBy,
		"update_time": time.Now().UTC(),
	}).Error; err != nil {
		response.Fail(c, "更新失败")
		return
	}
	response.Ok(c)
}

func (h *PostHandler) Delete(c *gin.Context) {
	idsStr := getPathParam(c, postIDsParam, legacyPostIDParam)
	ids := strings.Split(idsStr, ",")
	// 租户过滤防跨租户删（对齐 NestJS PostService.delete）
	if err := tenant.ApplyTenant(c, h.DB.Where("post_id IN (?)", ids)).Delete(&basemodel.SysPost{}).Error; err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

func (h *PostHandler) GetByID(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("postId"))
	var post basemodel.SysPost
	if err := tenant.ApplyTenant(c, h.DB).Where("post_id = ?", id).First(&post).Error; err != nil {
		// 对齐 NestJS PostController.one：未找到返回 code 200 + data:null（与 NoticeHandler 一致）
		if err == gorm.ErrRecordNotFound {
			response.Ok(c, nil)
			return
		}
		response.Fail(c, "岗位不存在")
		return
	}
	response.Ok(c, post)
}

func (h *PostHandler) Export(c *gin.Context) {
	var list []basemodel.SysPost
	query := tenant.ApplyTenant(c, h.DB.Model(&basemodel.SysPost{}))
	if postName := c.PostForm("postName"); postName != "" {
		query = query.Where("post_name LIKE ?", "%"+postName+"%")
	}
	if postCode := c.PostForm("postCode"); postCode != "" {
		query = query.Where("post_code LIKE ?", "%"+postCode+"%")
	}
	if status := c.PostForm("status"); status != "" {
		query = query.Where("status = ?", status)
	}
	if err := query.Order("post_sort ASC, create_time ASC").Limit(10000).Find(&list).Error; err != nil {
		response.Fail(c, "导出失败")
		return
	}
	rows := make([]map[string]interface{}, 0, len(list))
	for _, item := range list {
		rows = append(rows, map[string]interface{}{
			"postId":   item.PostID,
			"postCode": item.PostCode,
			"postName": item.PostName,
			"postSort": item.PostSort,
			"status":   item.Status,
		})
	}
	content, err := writeExcelWorkbook([]excelColumn{
		{key: "postId", label: "岗位ID"},
		{key: "postCode", label: "岗位编码"},
		{key: "postName", label: "岗位名称"},
		{key: "postSort", label: "显示顺序"},
		{key: "status", label: "状态"},
	}, rows)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	sendExcelFile(c, "post.xlsx", content)
}

// ========== NoticeHandler ==========

type NoticeHandler struct{ DB *gorm.DB }

func NewNoticeHandler(db *gorm.DB) *NoticeHandler { return &NoticeHandler{DB: db} }

func (h *NoticeHandler) List(c *gin.Context) {
	var list []basemodel.SysNotice
	var total int64
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	q := tenant.ApplyTenant(c, h.DB.Model(&basemodel.SysNotice{}))
	if title := c.Query("noticeTitle"); title != "" {
		q = q.Where("notice_title LIKE ?", "%"+title+"%")
	}
	if createBy := c.Query("createBy"); createBy != "" {
		q = q.Where("create_by LIKE ?", "%"+createBy+"%")
	}
	if noticeType := c.Query("noticeType"); noticeType != "" {
		q = q.Where("notice_type = ?", noticeType)
	}
	if err := q.Count(&total).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	if err := q.Order("notice_id DESC").Offset((pageNum - 1) * pageSize).Limit(pageSize).Find(&list).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	// 对齐 NestJS: 只返回这几个字段
	noticeRows := make([]map[string]interface{}, 0, len(list))
	for _, n := range list {
		noticeRows = append(noticeRows, map[string]interface{}{
			"noticeId":    n.NoticeID,
			"noticeTitle": n.NoticeTitle,
			"noticeType":  n.NoticeType,
			"status":      n.Status,
			"createBy":    n.CreateBy,
			"createTime":  n.CreateTime,
		})
	}
	response.OkPage(c, noticeRows, total)
}

func (h *NoticeHandler) Create(c *gin.Context) {
	var notice basemodel.SysNotice
	if c.ShouldBindJSON(&notice) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if notice.NoticeTitle == "" || notice.NoticeType == "" {
		response.ValidationFailed(c, "公告标题/类型不能为空")
		return
	}
	if len(notice.NoticeTitle) > 50 {
		response.ValidationFailed(c, "字段长度超出限制")
		return
	}
	operator := middleware.GetUserName(c)
	notice.CreateBy = operator
	notice.UpdateBy = operator
	if tid, ok := tenant.TenantIDForWrite(c); ok {
		notice.TenantID = tid
	}
	now := time.Now().UTC()
	notice.CreateTime = types.FlexTime{Time: now}
	notice.UpdateTime = types.FlexTime{Time: now}
	if err := h.DB.Create(&notice).Error; err != nil {
		response.Fail(c, "创建失败")
		return
	}
	response.Created(c)
}

func (h *NoticeHandler) Update(c *gin.Context) {
	var notice basemodel.SysNotice
	if c.ShouldBindJSON(&notice) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	notice.UpdateBy = middleware.GetUserName(c)
	// 租户过滤防跨租户改（对齐 NestJS addOrUpdate findById 校验）
	res := tenant.ApplyTenant(c, h.DB.Model(&basemodel.SysNotice{})).Where("notice_id = ?", notice.NoticeID).Updates(map[string]interface{}{
		"notice_title":   notice.NoticeTitle,
		"notice_type":    notice.NoticeType,
		"notice_content": notice.NoticeContent,
		"status":         notice.Status,
		"remark":         notice.Remark,
		"update_by":      notice.UpdateBy,
		"update_time":    time.Now().UTC(),
	})
	if res.Error != nil {
		response.Fail(c, "更新失败")
		return
	}
	// 影响 0 行时按原条件回查，区分记录已不存在/跨租户与同秒原样提交未变化
	if res.RowsAffected == 0 {
		var count int64
		if err := tenant.ApplyTenant(c, h.DB.Model(&basemodel.SysNotice{})).Where("notice_id = ?", notice.NoticeID).Count(&count).Error; err != nil {
			response.Fail(c, "更新失败")
			return
		}
		if count == 0 {
			response.Fail(c, "公告不存在或不属于当前租户")
			return
		}
	}
	response.Ok(c)
}

func (h *NoticeHandler) Delete(c *gin.Context) {
	idsStr := getPathParam(c, noticeIDsParam, legacyNoticeIDParam)
	// 租户过滤防跨租户删（对齐 NestJS NoticeService.delete）
	if err := tenant.ApplyTenant(c, h.DB.Where("notice_id IN (?)", strings.Split(idsStr, ","))).Delete(&basemodel.SysNotice{}).Error; err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

func (h *NoticeHandler) GetByID(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("noticeId"))
	var notice basemodel.SysNotice
	if err := tenant.ApplyTenant(c, h.DB).Where("notice_id = ?", id).First(&notice).Error; err != nil {
		if err == gorm.ErrRecordNotFound {
			response.Ok(c, nil)
			return
		}
		response.Fail(c, "公告不存在")
		return
	}
	response.Ok(c, notice)
}

// ========== OperLogHandler ==========

type OperLogHandler struct{ DB *gorm.DB }

func NewOperLogHandler(db *gorm.DB) *OperLogHandler { return &OperLogHandler{DB: db} }

var operLogSortWhitelist = map[string]string{
	"operId": "oper_id", "title": "title", "businessType": "business_type",
	"operName": "oper_name", "operTime": "oper_time", "status": "status",
}

func (h *OperLogHandler) List(c *gin.Context) {
	var list []basemodel.SysOperLog
	var total int64
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	q := h.DB.Model(&basemodel.SysOperLog{})
	if title := c.Query("title"); title != "" {
		q = q.Where("title LIKE ?", "%"+title+"%")
	}
	if operName := c.Query("operName"); operName != "" {
		q = q.Where("oper_name LIKE ?", "%"+operName+"%")
	}
	if businessType := c.Query("businessType"); businessType != "" {
		q = q.Where("business_type = ?", businessType)
	}
	if status := c.Query("status"); status != "" {
		q = q.Where("status = ?", status)
	}
	if b, ok := utils.BizBeginToUtc(c.Query("params[beginTime]")); ok {
		q = q.Where("oper_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(c.Query("params[endTime]")); ok {
		q = q.Where("oper_time < ?", e)
	}
	if err := q.Count(&total).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	if col := c.Query("orderByColumn"); col != "" {
		if dbCol, ok := operLogSortWhitelist[col]; ok {
			dir := "ASC"
			if c.Query("isAsc") == "descending" {
				dir = "DESC"
			}
			q = q.Order(dbCol + " " + dir)
		}
	}
	q = q.Order("oper_time DESC")
	if err := q.Offset((pageNum - 1) * pageSize).Limit(pageSize).Find(&list).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, list, total)
}

func (h *OperLogHandler) Delete(c *gin.Context) {
	ids := getPathParam(c, "operLogIds", "operIds")
	if err := h.DB.Where("oper_id IN (?)", ids).Delete(&basemodel.SysOperLog{}).Error; err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

func (h *OperLogHandler) Clean(c *gin.Context) {
	if err := h.DB.Where("1 = 1").Delete(&basemodel.SysOperLog{}).Error; err != nil {
		response.Fail(c, "清空失败")
		return
	}
	response.Ok(c)
}

func (h *OperLogHandler) Export(c *gin.Context) {
	var list []basemodel.SysOperLog
	query := h.DB.Model(&basemodel.SysOperLog{})
	if title := c.PostForm("title"); title != "" {
		query = query.Where("title LIKE ?", "%"+title+"%")
	}
	if operName := c.PostForm("operName"); operName != "" {
		query = query.Where("oper_name LIKE ?", "%"+operName+"%")
	}
	if businessType := c.PostForm("businessType"); businessType != "" {
		query = query.Where("business_type = ?", businessType)
	}
	if status := c.PostForm("status"); status != "" {
		query = query.Where("status = ?", status)
	}
	if b, ok := utils.BizBeginToUtc(c.PostForm("params[beginTime]")); ok {
		query = query.Where("oper_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(c.PostForm("params[endTime]")); ok {
		query = query.Where("oper_time < ?", e)
	}
	if err := query.Order("oper_id DESC").Limit(10000).Find(&list).Error; err != nil {
		response.Fail(c, "导出失败")
		return
	}
	rows := make([]map[string]interface{}, 0, len(list))
	for _, item := range list {
		rows = append(rows, map[string]interface{}{
			"operId":        item.OperID,
			"title":         item.Title,
			"requestMethod": item.RequestMethod,
			"operName":      item.OperName,
			"deptName":      item.DeptName,
			"operIp":        item.OperIP,
			"operLocation":  item.OperLocation,
			"status":        item.Status,
			"errorMsg":      item.ErrorMsg,
			"operTime":      item.OperTime,
		})
	}
	content, err := writeExcelWorkbook([]excelColumn{
		{key: "operId", label: "访问编号"},
		{key: "title", label: "系统模块"},
		{key: "requestMethod", label: "请求方式"},
		{key: "operName", label: "操作人员"},
		{key: "deptName", label: "部门名称"},
		{key: "operIp", label: "主机"},
		{key: "operLocation", label: "操作地点"},
		{key: "status", label: "操作状态"},
		{key: "errorMsg", label: "错误消息"},
		{key: "operTime", label: "操作日期"},
	}, rows)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	sendExcelFile(c, "operlog.xlsx", content)
}

// ========== LoginLogHandler ==========

type LoginLogHandler struct{ DB *gorm.DB }

func NewLoginLogHandler(db *gorm.DB) *LoginLogHandler { return &LoginLogHandler{DB: db} }

var loginLogSortWhitelist = map[string]string{
	"infoId": "info_id", "userName": "user_name", "ipaddr": "ipaddr",
	"loginTime": "login_time", "status": "status", "riskScore": "risk_score",
}

func (h *LoginLogHandler) List(c *gin.Context) {
	var list []basemodel.SysLoginLog
	var total int64
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	q := h.DB.Model(&basemodel.SysLoginLog{})
	if name := c.Query("userName"); name != "" {
		q = q.Where("user_name LIKE ?", "%"+name+"%")
	}
	if ipaddr := c.Query("ipaddr"); ipaddr != "" {
		q = q.Where("ipaddr LIKE ?", "%"+ipaddr+"%")
	}
	if status := c.Query("status"); status != "" {
		q = q.Where("status = ?", status)
	}
	if b, ok := utils.BizBeginToUtc(c.Query("params[beginTime]")); ok {
		q = q.Where("login_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(c.Query("params[endTime]")); ok {
		q = q.Where("login_time < ?", e)
	}
	if err := q.Count(&total).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	hasSort := false
	if col := c.Query("orderByColumn"); col != "" {
		if dbCol, ok := loginLogSortWhitelist[col]; ok {
			dir := "ASC"
			if c.Query("isAsc") == "descending" {
				dir = "DESC"
			}
			q = q.Order(dbCol + " " + dir)
			hasSort = true
		}
	}
	if !hasSort {
		q = q.Order("info_id DESC")
	}
	if err := q.Offset((pageNum - 1) * pageSize).Limit(pageSize).Find(&list).Error; err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, list, total)
}

func (h *LoginLogHandler) Delete(c *gin.Context) {
	ids := getPathParam(c, "logininforIds", "infoIds")
	if err := h.DB.Where("info_id IN (?)", ids).Delete(&basemodel.SysLoginLog{}).Error; err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

func (h *LoginLogHandler) Clean(c *gin.Context) {
	if err := h.DB.Where("1 = 1").Delete(&basemodel.SysLoginLog{}).Error; err != nil {
		response.Fail(c, "清空失败")
		return
	}
	response.Ok(c)
}

func (h *LoginLogHandler) Unlock(c *gin.Context) {
	response.OkMsg(c, "解锁成功")
}

func (h *LoginLogHandler) Export(c *gin.Context) {
	var list []basemodel.SysLoginLog
	query := h.DB.Model(&basemodel.SysLoginLog{})
	if userName := c.PostForm("userName"); userName != "" {
		query = query.Where("user_name LIKE ?", "%"+userName+"%")
	}
	if ipaddr := c.PostForm("ipaddr"); ipaddr != "" {
		query = query.Where("ipaddr LIKE ?", "%"+ipaddr+"%")
	}
	if status := c.PostForm("status"); status != "" {
		query = query.Where("status = ?", status)
	}
	if b, ok := utils.BizBeginToUtc(c.PostForm("params[beginTime]")); ok {
		query = query.Where("login_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(c.PostForm("params[endTime]")); ok {
		query = query.Where("login_time < ?", e)
	}
	if err := query.Order("info_id DESC").Limit(10000).Find(&list).Error; err != nil {
		response.Fail(c, "导出失败")
		return
	}
	rows := make([]map[string]interface{}, 0, len(list))
	for _, item := range list {
		rows = append(rows, map[string]interface{}{
			"infoId":        item.InfoID,
			"userName":      item.UserName,
			"ipaddr":        item.IPAddr,
			"loginLocation": item.LoginLoc,
			"browser":       item.Browser,
			"os":            item.OS,
			"status":        item.Status,
			"msg":           item.Msg,
			"loginTime":     item.LoginTime,
			"riskScore":     item.RiskScore,
			"riskDetail":    item.RiskDetail,
		})
	}
	content, err := writeExcelWorkbook([]excelColumn{
		{key: "infoId", label: "访问编号"},
		{key: "userName", label: "用户名称"},
		{key: "ipaddr", label: "地址"},
		{key: "loginLocation", label: "登录地点"},
		{key: "browser", label: "浏览器"},
		{key: "os", label: "操作系统"},
		{key: "status", label: "登录状态"},
		{key: "msg", label: "描述"},
		{key: "loginTime", label: "访问时间"},
		{key: "riskScore", label: "风险评分"},
		{key: "riskDetail", label: "风险详情"},
	}, rows)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	sendExcelFile(c, "logininfor.xlsx", content)
}
