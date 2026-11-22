package file

import (
	"io"
	"net/url"
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/internal/base/file/model"
	"server_go/internal/base/middleware"
	"server_go/pkg/response"
)

// Handler 文件管理控制器，对齐 NestJS FileController（/infra/file）
type Handler struct{ Svc *FileService }

func NewHandler(svc *FileService) *Handler { return &Handler{Svc: svc} }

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

// Upload 上传文件（multipart 字段名 file）
func (h *Handler) Upload(c *gin.Context) {
	fh, err := c.FormFile("file")
	if err != nil {
		response.Fail(c, "未接收到上传文件")
		return
	}
	f, err := fh.Open()
	if err != nil {
		response.Fail(c, "读取文件失败")
		return
	}
	defer f.Close()
	content, err := io.ReadAll(f)
	if err != nil {
		response.Fail(c, "读取文件失败")
		return
	}
	mime := fh.Header.Get("Content-Type")
	rec, err := h.Svc.Upload(fh.Filename, content, mime, int(fh.Size), middleware.GetUserName(c))
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, gin.H{"id": rec.ID, "name": rec.Name, "url": rec.URL, "size": rec.Size})
}

// Download 下载文件
func (h *Handler) Download(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	rec, content, err := h.Svc.GetContent(id)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	ct := rec.Type
	if ct == "" {
		ct = "application/octet-stream"
	}
	c.Header("Content-Type", ct)
	c.Header("Content-Disposition", "attachment; filename=\""+url.QueryEscape(rec.Name)+"\"")
	c.Data(200, ct, content)
}

// ========== 存储配置 ==========

func (h *Handler) ConfigList(c *gin.Context) {
	skip, take := page(c)
	rows, total, err := h.Svc.ConfigList(c.Query("name"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *Handler) AddConfig(c *gin.Context) {
	var body ConfigBody
	if c.ShouldBindJSON(&body) != nil || body.Name == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if body.Storage != "local" && body.Storage != "s3" && body.Storage != "ftp" && body.Storage != "sftp" {
		response.ValidationFailed(c, "storage 必须为 local/s3/ftp/sftp")
		return
	}
	cfg := &model.FileConfig{Name: body.Name, Storage: body.Storage, Config: body.Config, Master: body.Master}
	if err := h.Svc.AddConfig(cfg, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

func (h *Handler) UpdateConfig(c *gin.Context) {
	var body ConfigBody
	if c.ShouldBindJSON(&body) != nil || body.ID == 0 {
		response.ValidationFailed(c, "参数错误")
		return
	}
	cfg := &model.FileConfig{ID: body.ID, Name: body.Name, Storage: body.Storage, Config: body.Config, Master: body.Master}
	if err := h.Svc.UpdateConfig(cfg, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *Handler) SetMaster(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	if err := h.Svc.SetMaster(id); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *Handler) DeleteConfig(c *gin.Context) {
	if err := h.Svc.DeleteConfig(ids(c.Param("ids"))); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// ========== 文件 ==========

func (h *Handler) List(c *gin.Context) {
	skip, take := page(c)
	rows, total, err := h.Svc.FileList(c.Query("name"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *Handler) Delete(c *gin.Context) {
	if err := h.Svc.DeleteFile(ids(c.Param("ids"))); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// RegisterRoutes 注册文件管理路由（auth 为已套 JWTAuth 的组）。
// config/* 须在 :ids 兜底前声明，避免段冲突。
func RegisterRoutes(auth *gin.RouterGroup, db *gorm.DB, perm func(string) gin.HandlerFunc) {
	h := NewHandler(NewFileService(db))
	g := auth.Group("/infra/file")
	g.POST("/upload", perm("infra:file:add"), h.Upload)
	g.GET("/download/:id", perm("infra:file:query"), h.Download)
	// 存储配置
	g.GET("/config/list", perm("infra:file-config:query"), h.ConfigList)
	g.POST("/config", perm("infra:file-config:add"), h.AddConfig)
	g.PUT("/config", perm("infra:file-config:edit"), h.UpdateConfig)
	g.PUT("/config/:id/master", perm("infra:file-config:edit"), h.SetMaster)
	g.DELETE("/config/:ids", perm("infra:file-config:remove"), h.DeleteConfig)
	// 文件
	g.GET("/list", perm("infra:file:query"), h.List)
	g.DELETE("/:ids", perm("infra:file:remove"), h.Delete)
}
