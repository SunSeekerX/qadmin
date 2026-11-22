package apilog

import (
	"bytes"
	"encoding/json"
	"io"
	"os"
	"time"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/apilog/model"
	"server_go/internal/base/middleware"
	"server_go/pkg/types"
	"server_go/pkg/utils"
)

// apiAccessLogEnable 对齐 NestJS API_ACCESS_LOG_ENABLE（默认开启）
var apiAccessLogEnable = os.Getenv("API_ACCESS_LOG_ENABLE") != "false"

// captureWriter 截获响应体首段用于解析业务 code/msg
type captureWriter struct {
	gin.ResponseWriter
	buf *bytes.Buffer
}

const captureCap = 4096

func (w *captureWriter) Write(b []byte) (int, error) {
	if w.buf.Len() < captureCap {
		remain := captureCap - w.buf.Len()
		if len(b) <= remain {
			w.buf.Write(b)
		} else {
			w.buf.Write(b[:remain])
		}
	}
	return w.ResponseWriter.Write(b)
}

// Middleware 记录访问日志（异常额外记错误日志），对齐 NestJS ApiAccessLogInterceptor。
// 热路径：写入 fire-and-forget；API_ACCESS_LOG_ENABLE=false 关闭。
func Middleware(svc *ApiLogService) gin.HandlerFunc {
	return func(c *gin.Context) {
		if !apiAccessLogEnable {
			c.Next()
			return
		}
		start := time.Now()
		var reqBody []byte
		// 仅对小体积 JSON/表单读 body 记日志；multipart/大 body 跳过，避免消费流破坏上传
		if shouldCaptureBody(c) {
			reqBody, _ = readAndRestore(c)
		}
		cw := &captureWriter{ResponseWriter: c.Writer, buf: &bytes.Buffer{}}
		c.Writer = cw

		c.Next()

		go recordLog(svc, c, start, reqBody, cw.buf.Bytes())
	}
}

func recordLog(svc *ApiLogService, c *gin.Context, start time.Time, reqBody, respBody []byte) {
	defer func() { _ = recover() }()
	userID := middleware.GetUserID(c)
	params := buildParams(c, reqBody)
	now := time.Now().UTC()
	access := model.ApiAccessLog{
		UserID:        userID,
		RequestMethod: c.Request.Method,
		RequestURL:    truncate(c.Request.URL.RequestURI(), 255),
		RequestParams: truncate(params, 60000),
		UserIP:        c.ClientIP(),
		UserAgent:     truncate(c.Request.UserAgent(), 512),
		Status:        c.Writer.Status(),
		Duration:      int(time.Since(start).Milliseconds()),
		CreateTime:    types.FlexTime{Time: now},
	}
	// 解析业务 code/msg
	var env struct {
		Code int    `json:"code"`
		Msg  string `json:"msg"`
	}
	if json.Unmarshal(respBody, &env) == nil {
		access.ResultCode = env.Code
		access.ResultMsg = truncate(env.Msg, 512)
	} else {
		access.ResultCode = 200
	}
	if access.ResultCode == 0 {
		access.ResultCode = 200
	}
	if err := svc.AddAccessLog(&access); err != nil {
		return
	}

	// 仅服务端异常（HTTP >= 500）记错误日志
	if access.Status >= 500 {
		errLog := model.ApiErrorLog{
			UserID:           userID,
			RequestMethod:    c.Request.Method,
			RequestURL:       access.RequestURL,
			RequestParams:    access.RequestParams,
			UserIP:           access.UserIP,
			UserAgent:        access.UserAgent,
			ExceptionName:    "Error",
			ExceptionMessage: truncate(env.Msg, 60000),
			ProcessStatus:    "0",
			CreateTime:       types.FlexTime{Time: now},
		}
		// gin 收集的 panic/错误堆栈
		if len(c.Errors) > 0 {
			errLog.ExceptionMessage = truncate(c.Errors.String(), 60000)
		}
		_ = svc.AddErrorLog(&errLog)
	}
}

// buildParams 拼装脱敏后的 {query, body}（对齐 NestJS scrubSensitiveData）
func buildParams(c *gin.Context, reqBody []byte) string {
	out := map[string]any{}
	if q := c.Request.URL.RawQuery; q != "" {
		out["query"] = utils.ScrubQueryString(q)
	}
	if len(reqBody) > 0 {
		out["body"] = json.RawMessage(utils.ScrubSensitiveJSON(reqBody))
	}
	b, err := json.Marshal(out)
	if err != nil {
		return ""
	}
	return string(b)
}

// readAndRestore 读取请求体（上限 10KB）并恢复供后续 handler 再次读取
func readAndRestore(c *gin.Context) ([]byte, error) {
	const limit = 10240
	body, err := io.ReadAll(io.LimitReader(c.Request.Body, limit))
	c.Request.Body = io.NopCloser(io.MultiReader(bytes.NewReader(body), c.Request.Body))
	return body, err
}

// shouldCaptureBody 仅对小体积 JSON/x-www-form 请求读 body；multipart 与无 body 跳过
func shouldCaptureBody(c *gin.Context) bool {
	if c.Request.Body == nil {
		return false
	}
	ct := c.ContentType()
	return ct == "application/json" || ct == "application/x-www-form-urlencoded"
}

func truncate(s string, n int) string {
	if len(s) <= n {
		return s
	}
	return s[:n]
}
