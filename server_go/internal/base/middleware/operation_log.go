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
	"server_go/pkg/response"
	"server_go/pkg/utils"
)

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

		// 包装 ResponseWriter 捕获响应体（64KB 上限 + Unwrap 兼容）
		capture := response.NewCaptureWriter(c.Writer, response.DefaultCaptureLimit)
		c.Writer = capture

		c.Next()

		// 异步写入日志前同步提取所有请求/上下文值，严禁在后台协程中触碰已归还 sync.Pool 的 *gin.Context
		uid := GetUserID(c)
		rawQuery := ""
		if c.Request != nil && c.Request.URL != nil {
			rawQuery = c.Request.URL.RawQuery
		}
		respBody := capture.Body.String()
		statusCode := c.Writer.Status()
		clientIP := c.ClientIP()
		urlPath := c.Request.URL.Path
		method := c.Request.Method
		handlerName := c.HandlerName()
		errs := c.Errors.String()

		go func() {
			// 从 Redis pipeline 批量取操作人信息（1 RTT，对齐 NestJS interceptors.ts:151-156）
			var operName, deptName string
			if rds.Client != nil {
				ctx := context.Background()
				pipe := rds.Client.Pipeline()
				nameCmd := pipe.Get(ctx, rediskey.AdminName(uid))
				deptCmd := pipe.Get(ctx, rediskey.AdminDeptName(uid))
				if _, err := pipe.Exec(ctx); err != nil {
					logger.L.Errorf("[OperationLog] load operator info failed uid=%d err=%v", uid, err)
				}
				operName, _ = nameCmd.Result()
				deptName, _ = deptCmd.Result()
			}

			status := 0
			errorMsg := ""
			if statusCode >= 400 {
				status = 1
				errorMsg = errs
			}

			paramJSON, err := json.Marshal(map[string]interface{}{
				"body":  json.RawMessage(utils.ScrubSensitiveJSON(bodyBytes)),
				"query": utils.ScrubQueryString(rawQuery),
			})
			if err != nil {
				logger.L.Errorf("[OperationLog] marshal request snapshot failed url=%s method=%s err=%v", urlPath, method, err)
				paramJSON = []byte("{}")
			}

			// 响应体截断到 2000 字节（UTF-8 安全边界，防 MySQL utf8mb4 写入失败）
			jsonResult := utils.Truncate(respBody, 2000)
			errorMsg = utils.Truncate(errorMsg, 2000)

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
