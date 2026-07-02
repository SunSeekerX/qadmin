package middleware

// OperationLogInterceptor 操作审计日志
// 对标 NestJS OperationLogInterceptor (interceptors.ts:109-190)
// 记录增删改操作到 mon_oper_log 表

import (
	"bytes"
	"context"
	"encoding/json"
	"io"
	"time"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	basemodel "server_go/internal/base/model"
	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
	"server_go/pkg/utils"
)

// responseCapture 捕获响应体的 ResponseWriter 包装
type responseCapture struct {
	gin.ResponseWriter
	body *bytes.Buffer
}

func (w *responseCapture) Write(b []byte) (int, error) {
	w.body.Write(b)
	return w.ResponseWriter.Write(b)
}

func (w *responseCapture) WriteString(s string) (int, error) {
	w.body.WriteString(s)
	return w.ResponseWriter.WriteString(s)
}

// OperationLog 操作日志中间件
// businessType 对齐 NestJS decorators.ts:53: "2"=新增 "3"=修改 "4"=删除 "5"=授权 "6"=导出 "7"=导入 "8"=强退 "9"=清空
func OperationLog(db *gorm.DB, title string, businessType string) gin.HandlerFunc {
	return func(c *gin.Context) {
		// 读取请求体并恢复
		bodyBytes, err := io.ReadAll(c.Request.Body)
		if err != nil {
			logger.L.Errorf("[OperationLog] read request body failed url=%s method=%s err=%v", c.Request.URL.Path, c.Request.Method, err)
			bodyBytes = nil
		}
		c.Request.Body = io.NopCloser(bytes.NewReader(bodyBytes))

		// 包装 ResponseWriter 捕获响应体
		capture := &responseCapture{body: &bytes.Buffer{}, ResponseWriter: c.Writer}
		c.Writer = capture

		c.Next()

		// 异步写入日志
		respBody := capture.body.String()
		statusCode := c.Writer.Status()
		clientIP := c.ClientIP()
		urlPath := c.Request.URL.Path
		method := c.Request.Method
		handlerName := c.HandlerName()
		errs := c.Errors.String()

		go func() {
			userID, _ := c.Get(CtxUserID)
			uid, _ := userID.(int)

			// 从 Redis pipeline 批量取操作人信息（1 RTT，对齐 NestJS interceptors.ts:151-156）
			ctx := context.Background()
			pipe := rds.Client.Pipeline()
			nameCmd := pipe.Get(ctx, rediskey.AdminName(uid))
			deptCmd := pipe.Get(ctx, rediskey.AdminDeptName(uid))
			if _, err := pipe.Exec(ctx); err != nil {
				logger.L.Errorf("[OperationLog] load operator info failed uid=%d err=%v", uid, err)
			}
			operName, _ := nameCmd.Result()
			deptName, _ := deptCmd.Result()

			status := 0
			errorMsg := ""
			if statusCode >= 400 {
				status = 1
				errorMsg = errs
			}

			paramJSON, err := json.Marshal(map[string]interface{}{
				"body":  json.RawMessage(utils.ScrubSensitiveJSON(bodyBytes)),
				"query": utils.ScrubQueryString(c.Request.URL.RawQuery),
			})
			if err != nil {
				logger.L.Errorf("[OperationLog] marshal request snapshot failed url=%s method=%s err=%v", urlPath, method, err)
				paramJSON = []byte("{}")
			}

			// 响应体截断到 2000 字符（与数据库字段长度一致）
			jsonResult := respBody
			if len(jsonResult) > 2000 {
				jsonResult = jsonResult[:2000]
			}
			if len(errorMsg) > 2000 {
				errorMsg = errorMsg[:2000]
			}

			log := basemodel.SysOperLog{
				Title:         title,
				BusinessType:  businessType,
				Method:        handlerName,
				RequestMethod: method,
				OperatorType:  "1",
				OperName:      operName,
				DeptName:      deptName,
				OperURL:       urlPath,
				OperIP:        clientIP,
				OperParam:     string(paramJSON),
				JSONResult:    jsonResult,
				Status:        status,
				ErrorMsg:      errorMsg,
				OperTime:      time.Now().UTC().Format(utils.TimeFormatDateTime),
			}
			if err := db.Create(&log).Error; err != nil {
				logger.L.Errorf("[OperationLog] create log failed url=%s method=%s err=%v", urlPath, method, err)
			}
		}()
	}
}
