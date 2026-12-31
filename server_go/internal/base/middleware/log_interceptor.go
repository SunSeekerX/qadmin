package middleware

import (
	"bytes"
	"encoding/json"
	"fmt"
	"io"
	"strings"
	"time"

	"github.com/gin-gonic/gin"

	"server_go/pkg/logger"
	"server_go/pkg/reqtrace"
)

var logInterceptorLog = logger.Named("LogInterceptor")

const respBodyCap = 4096
const reqBodyLogLimit = 10240

type responseBodyWriter struct {
	gin.ResponseWriter
	body *bytes.Buffer
}

func (w *responseBodyWriter) Write(b []byte) (int, error) {
	if w.body.Len() < respBodyCap {
		remain := respBodyCap - w.body.Len()
		if len(b) <= remain {
			w.body.Write(b)
		} else {
			w.body.Write(b[:remain])
		}
	}
	return w.ResponseWriter.Write(b)
}

func (w *responseBodyWriter) WriteString(s string) (int, error) {
	if w.body.Len() < respBodyCap {
		remain := respBodyCap - w.body.Len()
		if len(s) <= remain {
			w.body.WriteString(s)
		} else {
			w.body.WriteString(s[:remain])
		}
	}
	return w.ResponseWriter.WriteString(s)
}

func isTextualContentType(ct string) bool {
	if ct == "" {
		return true
	}
	ct = strings.ToLower(ct)
	if strings.Contains(ct, "octet-stream") || strings.Contains(ct, "event-stream") ||
		strings.HasPrefix(ct, "image/") || strings.HasPrefix(ct, "audio/") ||
		strings.HasPrefix(ct, "video/") || strings.Contains(ct, "zip") ||
		strings.Contains(ct, "protobuf") || strings.Contains(ct, "grpc") {
		return false
	}
	return true
}

func isJSONLikeRequest(ct string) bool {
	return ct == "" || strings.Contains(ct, "json") || strings.Contains(ct, "text/plain") || strings.Contains(ct, "form-urlencoded")
}

// LogInterceptor 请求日志中间件（对标 NestJS LogInterceptor）
func LogInterceptor() gin.HandlerFunc {
	return func(c *gin.Context) {
		start := time.Now()
		isDebug := logger.IsDebugEnabled()

		// 只对 JSON 类请求读 body 做日志，跳过 multipart/文件上传
		var reqBody string
		if isDebug && c.Request.Body != nil {
			ct := c.Request.Header.Get("Content-Type")
			if isJSONLikeRequest(ct) {
				peek, _ := io.ReadAll(io.LimitReader(c.Request.Body, reqBodyLogLimit+1))
				c.Request.Body = io.NopCloser(io.MultiReader(bytes.NewReader(peek), c.Request.Body))
				if len(peek) > reqBodyLogLimit {
					reqBody = string(logger.TrimIncompleteUTF8Tail(peek[:reqBodyLogLimit]))
				} else if len(peek) > 0 {
					reqBody = string(peek)
				}
			}
		}

		var respWriter *responseBodyWriter
		if isDebug {
			respWriter = &responseBodyWriter{body: bytes.NewBuffer(make([]byte, 0, 512)), ResponseWriter: c.Writer}
			c.Writer = respWriter
		}

		defer func() {
			duration := time.Since(start).Milliseconds()
			status := c.Writer.Status()
			method := c.Request.Method
			path := c.Request.URL.RequestURI()
			ip := c.ClientIP()
			accessLines := 0

			// trace 追加进 msg 而非只做结构化字段：人读那一行时就能直接拿号去 grep 全链路，
			// 不必再切到 JSON 视图。与 NestJS LogInterceptor 的 ${logTrace(res)} 同形态
			extra := fmt.Sprintf(" | %dms | %s%s", duration, ip, reqtrace.LogTraceGin(c))
			var msg string
			if logger.IsCompactMode() {
				msg = logger.FormatBriefAccessMessage(status, method, path, extra, logger.BriefInterceptorAccessCols())
				accessLines = strings.Count(msg, "\n") + 1
			} else {
				msg = fmt.Sprintf("%d | %s %s%s", status, method, path, extra)
			}
			// 5xx 不附日志中间件自身的无意义堆栈，避免单次失败请求刷出多行堆栈
			if status >= 500 {
				logInterceptorLog.ErrorNoStack(msg)
			} else if status >= 400 {
				logInterceptorLog.Warn(msg)
			} else {
				logInterceptorLog.Info(msg)
			}

			if isDebug {
				if logger.IsCompactMode() {
					if true {
						reqLine := logger.FormatBriefSingleLine(buildCompactParamsStr(c, reqBody), logger.BriefInterceptorBodyCols())
						resLine := ""
						if respWriter != nil && respWriter.body != nil && respWriter.body.Len() > 0 && isTextualContentType(c.Writer.Header().Get("Content-Type")) {
							resLine = logger.FormatBriefSingleLine(respWriter.body.String(), logger.BriefInterceptorBodyCols())
						}
						for _, line := range logger.FormatBriefBodyMessages(reqLine, resLine, 3-accessLines, logger.BriefInterceptorAccessCols()) {
							logInterceptorLog.Debug(line)
						}
					}
				} else {
					paramsStr := buildParamsStr(c, reqBody)
					logInterceptorLog.Debugf("=> %s", truncate(paramsStr, 2000))

					if respWriter != nil && respWriter.body.Len() > 0 {
						respCT := c.Writer.Header().Get("Content-Type")
						if isTextualContentType(respCT) {
							respText := string(logger.TrimIncompleteUTF8Tail(respWriter.body.Bytes()))
							logInterceptorLog.Debugf("<= %s", truncate(respText, 2000))
						}
					}
				}
			}
		}()

		c.Next()
	}
}

func buildParamsStr(c *gin.Context, body string) string {
	params := make(map[string]string)
	for _, p := range c.Params {
		params[p.Key] = p.Value
	}
	query := make(map[string]interface{})
	for k, v := range c.Request.URL.Query() {
		if len(v) == 1 {
			query[k] = v[0]
		} else {
			query[k] = v
		}
	}

	result := map[string]interface{}{
		"params": params,
		"query":  query,
	}
	if body != "" {
		var bodyObj interface{}
		if json.Unmarshal([]byte(body), &bodyObj) == nil {
			result["body"] = bodyObj
		} else {
			result["body"] = body
		}
	}
	b, _ := json.Marshal(result)
	return string(b)
}

// buildCompactParamsStr 简约模式仅序列化非空的 params/query/body; 全空时返回空串以省略无意义的 => 行.
func buildCompactParamsStr(c *gin.Context, body string) string {
	result := make(map[string]interface{}, 3)
	if len(c.Params) > 0 {
		params := make(map[string]string, len(c.Params))
		for _, p := range c.Params {
			params[p.Key] = p.Value
		}
		result["params"] = params
	}
	if rawQuery := c.Request.URL.Query(); len(rawQuery) > 0 {
		query := make(map[string]interface{}, len(rawQuery))
		for k, v := range rawQuery {
			if len(v) == 1 {
				query[k] = v[0]
			} else {
				query[k] = v
			}
		}
		result["query"] = query
	}
	if body != "" {
		var bodyObj interface{}
		if json.Unmarshal([]byte(body), &bodyObj) == nil {
			if m, ok := bodyObj.(map[string]interface{}); !ok || len(m) > 0 {
				result["body"] = bodyObj
			}
		} else {
			result["body"] = body
		}
	}
	if len(result) == 0 {
		return ""
	}
	b, _ := json.Marshal(result)
	return string(b)
}

func truncate(s string, maxLen int) string {
	if len(s) <= maxLen {
		return s
	}
	return s[:maxLen] + "..."
}
