package gen

import (
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/gen/model"
	"server_go/internal/base/httputil"
	"server_go/pkg/response"
)

// GenHandler 代码生成控制器，对齐 NestJS GenController（/tool/gen）
type GenHandler struct{ Svc *GenService }

func NewGenHandler(svc *GenService) *GenHandler { return &GenHandler{Svc: svc} }

// List 已导入生成表分页
func (h *GenHandler) List(c *gin.Context) {
	skip, take := httputil.Page(c)
	rows, total, err := h.Svc.List(c.Query("tableName"), c.Query("tableComment"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

// DbList 数据库待导入表分页
func (h *GenHandler) DbList(c *gin.Context) {
	skip, take := httputil.Page(c)
	rows, total, err := h.Svc.ListDbTables(c.Query("tableName"), c.Query("tableComment"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

// Preview 预览生成代码
func (h *GenHandler) Preview(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("tableId"))
	files, err := h.Svc.Preview(id)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, files)
}

// GenCode 生成代码到磁盘
func (h *GenHandler) GenCode(c *gin.Context) {
	dir, err := h.Svc.GenCode(c.Param("tableName"))
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, gin.H{"path": dir})
}

func (h *GenHandler) BatchGenCode(c *gin.Context) {
	names := make([]string, 0)
	for _, name := range strings.Split(c.Query("tables"), ",") {
		if name = strings.TrimSpace(name); name != "" {
			names = append(names, name)
		}
	}
	data, err := h.Svc.BatchGenCode(names)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	c.Header("Content-Disposition", `attachment; filename="qadmin.zip"`)
	c.Data(200, "application/zip", data)
}

// SynchDb 同步数据库结构
func (h *GenHandler) SynchDb(c *gin.Context) {
	if err := h.Svc.SynchDb(c.Param("tableName")); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// GetInfo 表 + 字段详情（res.data = { info, rows, tables }）
func (h *GenHandler) GetInfo(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("tableId"))
	table, err := h.Svc.GetInfo(id)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, gin.H{"info": table, "rows": table.Columns, "tables": []any{}})
}

// ImportTable 导入表（tables=a,b 查询参数）
func (h *GenHandler) ImportTable(c *gin.Context) {
	tables := strings.Split(c.Query("tables"), ",")
	names := make([]string, 0, len(tables))
	for _, t := range tables {
		if t = strings.TrimSpace(t); t != "" {
			names = append(names, t)
		}
	}
	if err := h.Svc.ImportTables(names); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// Update 修改生成配置
func (h *GenHandler) Update(c *gin.Context) {
	var body struct {
		model.GenTable
		Columns []model.GenTableColumn `json:"columns"`
	}
	if c.ShouldBindJSON(&body) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.Update(&body.GenTable, body.Columns); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// Delete 删除生成配置（tableIds=a,b）
func (h *GenHandler) Delete(c *gin.Context) {
	if err := h.Svc.Delete(httputil.ParseIDs(c.Param("tableIds"))); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// RegisterRoutes 注册代码生成路由，对齐 NestJS GenController（/tool/gen）。
// auth 为已套 JWTAuth 的组；perm 为权限中间件工厂。注意 :tableId 兜底路由须放在具体路由之后。
func RegisterRoutes(auth *gin.RouterGroup, svc *GenService, perm func(string) gin.HandlerFunc) {
	h := NewGenHandler(svc)
	g := auth.Group("/tool/gen")
	g.GET("/list", perm("tool:gen:list"), h.List)
	g.GET("/db/list", perm("tool:gen:list"), h.DbList)
	g.GET("/preview/:tableId", perm("tool:gen:preview"), h.Preview)
	g.GET("/genCode/:tableName", perm("tool:gen:code"), h.GenCode)
	g.GET("/synchDb/:tableName", perm("tool:gen:edit"), h.SynchDb)
	g.GET("/batchGenCode", perm("tool:gen:code"), h.BatchGenCode)
	g.POST("/importTable", perm("tool:gen:import"), h.ImportTable)
	g.PUT("", perm("tool:gen:edit"), h.Update)
	g.DELETE("/:tableIds", perm("tool:gen:remove"), h.Delete)
	// 兜底详情路由放最后，避免吞掉 list/db 等
	g.GET("/:tableId", perm("tool:gen:query"), h.GetInfo)
}
