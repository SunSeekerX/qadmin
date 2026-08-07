// Package reqtrace 请求诊断 trace：入口生成短 id，写响应头与 gin context，
// access 行与业务日志一律拼 LogTrace，报障后按号把一次请求的全部日志行捞回来。
//
// 与 NestJS common/request_trace.ts 逐语义一致（同样的头名、同样的 " trace=xxx" 日志片段），
// 改一端必同步：两端格式一致才能用同一条 grep 同时捞两个后端的同一次故障。
//
// 独立成包而不塞进 pkg/logger：这是对外 HTTP 契约（用户报障时提供该号、运维据此捞日志），
// 不是日志设施；且写入方在 middleware、读取方在各业务 service，落在 pkg 层两边都能引用。
package reqtrace

import (
	crand "crypto/rand"
	"encoding/hex"

	"github.com/gin-gonic/gin"
)

// Header 响应头名。收口成常量而非各处写字面量：任一处拼写漂移都不报错，
// 只是那条链从此查不到（同 llysc pkg/tracehdr 的理由）
const Header = "X-Request-Id"

// ctxKey gin context 里存 trace id 的键。用私有常量避免与业务键撞名
const ctxKey = "_traceId"

// maxInboundLen 客户端传入 trace id 的长度上限：它会被原样打进日志与响应头，
// 放任长度会让单条日志被撑大、放任字符会让日志被注入换行
const maxInboundLen = 64

// nextTraceID 随机短 id：多实例与跨端（Go/NestJS 同时在跑）都不撞号，故用随机而非自增。
// 前缀 g 标记 Go 产出（NestJS 侧用 n），便于一眼看出这条请求由哪个后端处理
func nextTraceID() string {
	b := make([]byte, 5)
	if _, err := crand.Read(b); err != nil {
		return "g0"
	}
	return "g" + hex.EncodeToString(b)
}

// isURLSafe 只接受 URL 安全短串（字母数字与 _-），其余一律弃用并本地重新生成
func isURLSafe(s string) bool {
	if s == "" || len(s) > maxInboundLen {
		return false
	}
	for i := 0; i < len(s); i++ {
		c := s[i]
		if (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' {
			continue
		}
		return false
	}
	return true
}

// Middleware 全局中间件：必须挂在所有中间件最前，覆盖 404、限流拒绝、鉴权失败——
// 那几类恰是报障高发区，挂在业务 handler 里就正好漏掉它们。
// 客户端已带该头时沿用（网关/前端可能已生成），否则本地生成。
func Middleware() gin.HandlerFunc {
	return func(c *gin.Context) {
		traceID := c.GetHeader(Header)
		if !isURLSafe(traceID) {
			traceID = nextTraceID()
		}
		c.Set(ctxKey, traceID)
		c.Header(Header, traceID)
		c.Next()
	}
}

// FromGin 取本次请求的 trace id（无则空串）
func FromGin(c *gin.Context) string {
	if c == nil {
		return ""
	}
	if v, ok := c.Get(ctxKey); ok {
		if s, ok := v.(string); ok {
			return s
		}
	}
	return ""
}

// LogTrace 拼成日志片段（空 trace 返回空串，不产出裸 " trace="）。
//
// 单一实现收口：业务日志一律拼本函数，禁止各处内联 " trace=" + id。
// 理由：调用点会长到几百个，内联时极易误传别的「请求级」字段（会被重试链改写的 id），
// 收口成一个函数后，改口径只动一处（llysc 侧曾因内联误传 *string 打出指针地址）。
func LogTrace(traceID string) string {
	if traceID == "" {
		return ""
	}
	return " trace=" + traceID
}

// LogTraceGin 同 LogTrace，但直接接 *gin.Context 并容忍 nil。
// 存在理由：日志是可观测设施，绝不该由它把业务路径打崩——凡 c 由参数传入、
// 签名允许 nil 的调用面一律用本函数，禁止在调用点写 c.GetString(...)。
func LogTraceGin(c *gin.Context) string {
	return LogTrace(FromGin(c))
}
