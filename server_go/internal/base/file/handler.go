package file

import (
	"net/http"
	"net/url"
	"strconv"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/file/model"
	"server_go/internal/base/httputil"
	"server_go/internal/base/middleware"
	"server_go/pkg/response"
	"server_go/pkg/types"
	"server_go/pkg/uploadguard"
)

// ConfigBody 存储配置新增/编辑请求
type ConfigBody struct {
	ID      int           `json:"id"`
	Name    string        `json:"name"`
	Storage string        `json:"storage"`
	Config  types.JSONMap `json:"config"`
	Master  string        `json:"master"`
}

// Handler 文件管理控制器，对齐 NestJS FileController（/infra/file）
type Handler struct{ Svc *FileService }

func NewHandler(svc *FileService) *Handler { return &Handler{Svc: svc} }

// Upload 上传文件（multipart 字段名 file）
func (h *Handler) Upload(c *gin.Context) {
	if c.Request.ContentLength > uploadguard.MaxSingleBodySize {
		response.FailStatus(c, http.StatusRequestEntityTooLarge, 413, "文件大小超过 20MB 限制")
		return
	}
	uploadguard.LimitRequestBody(c, uploadguard.MaxSingleBodySize)

	fh, err := c.FormFile("file")
	if err != nil {
		if uploadguard.IsBodyTooLarge(err) {
			response.FailStatus(c, http.StatusRequestEntityTooLarge, 413, "文件大小超过 20MB 限制")
			return
		}
		response.Fail(c, "未接收到上传文件")
		return
	}
	vf, err := uploadguard.ReadAndValidate(fh, uploadguard.KindCommon, uploadguard.MaxUploadSize)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	rec, err := h.Svc.Upload(vf.OriginalName, vf.Content, vf.SafeMIME, len(vf.Content), middleware.GetUserName(c))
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
	safeName := uploadguard.SanitizeFilename(rec.Name)
	c.Header("X-Content-Type-Options", "nosniff")
	c.Header("Content-Security-Policy", "default-src 'none'; sandbox")
	c.Header("Content-Type", ct)
	c.Header("Content-Disposition", "attachment; filename=\""+url.QueryEscape(safeName)+"\"")
	c.Data(200, ct, content)
}

// ========== 存储配置 ==========

func (h *Handler) ConfigList(c *gin.Context) {
	skip, take := httputil.Page(c)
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
	if err := h.Svc.DeleteConfig(httputil.ParseIDs(c.Param("ids"))); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// ========== 文件 ==========

func (h *Handler) List(c *gin.Context) {
	skip, take := httputil.Page(c)
	rows, total, err := h.Svc.FileList(c.Query("name"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *Handler) Delete(c *gin.Context) {
	if err := h.Svc.DeleteFile(httputil.ParseIDs(c.Param("ids"))); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// RegisterRoutes 注册文件管理路由（auth 为已套 JWTAuth 的组）。
// config/* 须在 :ids 兜底前声明，避免段冲突。
func RegisterRoutes(auth *gin.RouterGroup, svc *FileService, perm func(string) gin.HandlerFunc) {
	h := NewHandler(svc)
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
