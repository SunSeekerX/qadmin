package handler

// 文件上传 handler
// 对标 NestJS common/upload.controller.ts

import (
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"time"

	"github.com/gin-gonic/gin"
	"github.com/google/uuid"

	"server_go/config"
	"server_go/pkg/response"
	"server_go/pkg/utils"
)

type UploadHandler struct{}

func NewUploadHandler() *UploadHandler {
	return &UploadHandler{}
}

// Upload POST /common/upload — 单文件上传
func (h *UploadHandler) Upload(c *gin.Context) {
	file, err := c.FormFile("file")
	if err != nil {
		response.Fail(c, "请选择文件")
		return
	}

	savePath, urlPath, err := saveFile(file.Filename, file.Header.Get("Content-Type"))
	if err != nil {
		response.Fail(c, "创建目录失败")
		return
	}

	if err := c.SaveUploadedFile(file, savePath); err != nil {
		response.Fail(c, "保存文件失败")
		return
	}

	response.Ok(c, map[string]interface{}{
		"fileName":     urlPath,
		"originalname": file.Filename,
		"mimetype":     file.Header.Get("Content-Type"),
	})
}

// Uploads POST /common/uploads — 多文件上传
func (h *UploadHandler) Uploads(c *gin.Context) {
	form, err := c.MultipartForm()
	if err != nil {
		response.Fail(c, "请选择文件")
		return
	}

	files := form.File["files"]
	if len(files) == 0 {
		response.Fail(c, "请选择文件")
		return
	}

	var results []map[string]interface{}
	for _, file := range files {
		savePath, urlPath, err := saveFile(file.Filename, file.Header.Get("Content-Type"))
		if err != nil {
			continue
		}
		if err := c.SaveUploadedFile(file, savePath); err != nil {
			continue
		}
		results = append(results, map[string]interface{}{
			"fileName":     urlPath,
			"originalname": file.Filename,
			"mimetype":     file.Header.Get("Content-Type"),
		})
	}

	response.Ok(c, results)
}

// saveFile 生成保存路径和 URL 路径
// 对齐 NestJS upload.util.ts: 无扩展名时用 mimetype 推导
func saveFile(originalName string, contentType string) (savePath, urlPath string, err error) {
	uploadDir := config.C.App.UploadPath
	if uploadDir == "" {
		uploadDir = "uploads"
	}

	// 按日期分目录
	dateDir := time.Now().Format(utils.TimeFormatDate)
	dir := filepath.Join(uploadDir, dateDir)
	if err = os.MkdirAll(dir, 0755); err != nil {
		return
	}

	ext := strings.ToLower(filepath.Ext(originalName))
	if ext == "" && contentType != "" {
		// 对齐 NestJS upload.util.ts: new MIMEType(file.mimetype).subtype
		// image/jpeg -> .jpeg, image/png -> .png
		mediaType := strings.SplitN(contentType, ";", 2)[0]
		parts := strings.SplitN(strings.TrimSpace(mediaType), "/", 2)
		if len(parts) == 2 && parts[1] != "" {
			ext = "." + parts[1]
		}
	}
	fileName := strings.ReplaceAll(uuid.New().String(), "-", "") + ext

	savePath = filepath.Join(dir, fileName)
	urlPath = fmt.Sprintf("/upload/%s/%s", dateDir, fileName)
	return
}
