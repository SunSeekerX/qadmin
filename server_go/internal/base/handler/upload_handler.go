package handler

// 文件上传 handler
// 对标 NestJS common/upload.controller.ts，统一走 pkg/uploadguard 执行大小、扩展名白名单、魔数与安全路径校验。

import (
	"fmt"
	"net/http"

	"github.com/gin-gonic/gin"

	"server_go/config"
	"server_go/pkg/response"
	"server_go/pkg/uploadguard"
)

type UploadHandler struct{}

func NewUploadHandler() *UploadHandler {
	return &UploadHandler{}
}

// Upload POST /common/upload — 单文件上传
func (h *UploadHandler) Upload(c *gin.Context) {
	if c.Request.ContentLength > uploadguard.MaxSingleBodySize {
		response.FailStatus(c, http.StatusRequestEntityTooLarge, 413, "文件大小超过 20MB 限制")
		return
	}
	uploadguard.LimitRequestBody(c, uploadguard.MaxSingleBodySize)

	file, err := c.FormFile("file")
	if err != nil {
		if uploadguard.IsBodyTooLarge(err) {
			response.FailStatus(c, http.StatusRequestEntityTooLarge, 413, "文件大小超过 20MB 限制")
			return
		}
		response.Fail(c, "请选择文件")
		return
	}

	vf, err := uploadguard.ReadAndValidate(file, uploadguard.KindCommon, uploadguard.MaxUploadSize)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}

	_, urlPath, err := uploadguard.SaveValidatedToLocal(config.C.App.UploadPath, vf)
	if err != nil {
		response.Fail(c, "保存文件失败")
		return
	}

	response.Ok(c, map[string]interface{}{
		"fileName":     urlPath,
		"originalname": vf.OriginalName,
		"mimetype":     vf.SafeMIME,
		"size":         len(vf.Content),
	})
}

// Uploads POST /common/uploads — 多文件上传
func (h *UploadHandler) Uploads(c *gin.Context) {
	if c.Request.ContentLength > uploadguard.MaxBatchBodySize {
		response.FailStatus(c, http.StatusRequestEntityTooLarge, 413, "批量上传请求体超出大小限制")
		return
	}
	uploadguard.LimitRequestBody(c, uploadguard.MaxBatchBodySize)

	form, err := c.MultipartForm()
	if err != nil {
		if uploadguard.IsBodyTooLarge(err) {
			response.FailStatus(c, http.StatusRequestEntityTooLarge, 413, "批量上传请求体超出大小限制")
			return
		}
		response.Fail(c, "请选择文件")
		return
	}

	files := form.File["files"]
	if len(files) == 0 {
		response.Fail(c, "请选择文件")
		return
	}
	if len(files) > uploadguard.MaxBatchFiles {
		response.Fail(c, fmt.Sprintf("单次最多上传 %d 个文件", uploadguard.MaxBatchFiles))
		return
	}

	validated := make([]*uploadguard.ValidatedFile, 0, len(files))
	for _, file := range files {
		vf, err := uploadguard.ReadAndValidate(file, uploadguard.KindCommon, uploadguard.MaxUploadSize)
		if err != nil {
			response.Fail(c, err.Error())
			return
		}
		validated = append(validated, vf)
	}

	results := make([]map[string]interface{}, 0, len(validated))
	for _, vf := range validated {
		_, urlPath, err := uploadguard.SaveValidatedToLocal(config.C.App.UploadPath, vf)
		if err != nil {
			response.Fail(c, "保存文件失败")
			return
		}
		results = append(results, map[string]interface{}{
			"fileName":     urlPath,
			"originalname": vf.OriginalName,
			"mimetype":     vf.SafeMIME,
			"size":         len(vf.Content),
		})
	}

	response.Ok(c, results)
}
