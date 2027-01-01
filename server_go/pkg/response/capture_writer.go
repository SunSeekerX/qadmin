package response

import (
	"bytes"
	"net/http"

	"github.com/gin-gonic/gin"
)

// DefaultCaptureLimit 默认响应体捕获上限（64KB）
const DefaultCaptureLimit = 64 * 1024

// CaptureWriter 包装 gin.ResponseWriter，按字节上限截留响应体供日志/审计/错误观测使用，并支持 http.ResponseController.Unwrap
type CaptureWriter struct {
	gin.ResponseWriter
	Body     *bytes.Buffer
	MaxBytes int
}

// NewCaptureWriter 创建带上限的响应捕获包装器（maxBytes <= 0 时回退 DefaultCaptureLimit）
func NewCaptureWriter(w gin.ResponseWriter, maxBytes int) *CaptureWriter {
	if maxBytes <= 0 {
		maxBytes = DefaultCaptureLimit
	}
	initCap := 512
	if maxBytes < initCap {
		initCap = maxBytes
	}
	return &CaptureWriter{
		ResponseWriter: w,
		Body:           bytes.NewBuffer(make([]byte, 0, initCap)),
		MaxBytes:       maxBytes,
	}
}

func (w *CaptureWriter) capture(data []byte) {
	if w.Body.Len() < w.MaxBytes {
		remain := w.MaxBytes - w.Body.Len()
		if len(data) <= remain {
			w.Body.Write(data)
		} else {
			w.Body.Write(data[:remain])
		}
	}
}

func (w *CaptureWriter) Write(b []byte) (int, error) {
	w.capture(b)
	return w.ResponseWriter.Write(b)
}

func (w *CaptureWriter) WriteString(s string) (int, error) {
	if w.Body.Len() < w.MaxBytes {
		remain := w.MaxBytes - w.Body.Len()
		if len(s) <= remain {
			w.Body.WriteString(s)
		} else {
			w.Body.WriteString(s[:remain])
		}
	}
	return w.ResponseWriter.WriteString(s)
}

// Unwrap 实现 http.ResponseController 约定的底层拆包接口（SSE/Flush 兼容）
func (w *CaptureWriter) Unwrap() http.ResponseWriter {
	return w.ResponseWriter
}
