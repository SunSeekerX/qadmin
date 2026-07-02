package i18n

import (
	"fmt"
	"net/http"
)

// 统一业务错误码注册表，与 NestJS server/src/common/i18n/error_code.ts 逐字对齐（跨后端契约）
// map key = 对外语义错误码（写入信封 errCode 字段，语言无关，客户端可 key off）
// def.Key = i18n catalog key（按请求语言渲染 msg）
// def.Status = body code：0=默认(HTTP 200 / body code 500)；401=会话失效；其余按语义

type bizErrorDef struct {
	Key    string
	Status int
}

// 注册新错误码：加一行，并在 locales.go 各语言包补齐 Key
var bizErrors = map[string]bizErrorDef{
	// 登录流程（默认 body code 500）
	"CAPTCHA_ERROR":       {Key: "captcha.error"},
	"USER_PASSWORD_ERROR": {Key: "user.password_error"},
	"TENANT_MISSING":      {Key: "tenant.missing"},
	// 会话/令牌校验失败（body code 401，前端触发重新登录）
	"SESSION_EXPIRED":   {Key: "common.unauthorized", Status: 401},
	"USER_INFO_CHANGED": {Key: "user.info_changed", Status: 401},
	"USER_NOT_EXIST":    {Key: "user.not_exist_or_deleted", Status: 401},
	"USER_DISABLED":     {Key: "user.disabled", Status: 401},
	"TENANT_CHANGED":    {Key: "tenant.changed", Status: 401},
	// 通用
	"FORBIDDEN":         {Key: "common.forbidden", Status: 403},
	"NOT_FOUND":         {Key: "common.not_found"},
	"VALIDATION_FAILED": {Key: "common.validation_failed", Status: 400},
	// 租户校验（认证链路 validTenant：不存在/停用/过期拒绝登录 → 403）
	"TENANT_NOT_EXIST": {Key: "tenant.not_exist", Status: 403},
	"TENANT_DISABLED":  {Key: "tenant.disabled", Status: 403},
	"TENANT_EXPIRED":   {Key: "tenant.expired", Status: 403},
}

// BizError 业务异常：携带语义码与渲染参数，msg 延迟到 handler 边界（已知 lang）渲染
// Go service 不传 ctx，故不在 service 内渲染文案；error 接口的 Error() 用默认语言兜底
type BizError struct {
	Code string         // 对外语义错误码（errCode 字段）
	Key  string         // catalog key
	Args map[string]any // 占位参数
}

func (e *BizError) Error() string {
	return T(defaultLang(), e.Key, e.Args)
}

// Status 返回 body code：401/403/400 等，0 表默认（由信封层转 500）
func (e *BizError) Status() int {
	return bizErrors[e.Code].Status
}

// Biz 抛业务异常：code 必须已注册，否则 panic（开发期暴露漏注册）
func Biz(code string, args map[string]any) *BizError {
	def, ok := bizErrors[code]
	if !ok {
		panic(fmt.Sprintf("[i18n] 未注册的错误码: %s", code))
	}
	return &BizError{Code: code, Key: def.Key, Args: args}
}

// Render 按指定语言渲染 BizError 的 msg（handler 边界调用）
func (e *BizError) Render(lang string) string {
	return T(lang, e.Key, e.Args)
}

// HTTPStatus 返回应写的 HTTP 状态码：401 走 200（对齐 NestJS ApiException），其余按 body code
func (e *BizError) HTTPStatus() int {
	status := e.Status()
	if status == 401 {
		return http.StatusOK
	}
	if status == 0 {
		return http.StatusOK
	}
	return status
}

// BodyCode 返回信封 code 字段：401→401，0→500，其余原值
func (e *BizError) BodyCode() int {
	status := e.Status()
	if status == 0 {
		return 500
	}
	return status
}

func toStr(v any) string {
	return fmt.Sprintf("%v", v)
}

// AsBizError 类型断言：若 err 是 *BizError 返回它，否则 false
func AsBizError(err error) (*BizError, bool) {
	be, ok := err.(*BizError)
	return be, ok
}
