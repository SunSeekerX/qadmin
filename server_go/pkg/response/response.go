package response

import (
	"net/http"
	"runtime/debug"

	"github.com/gin-gonic/gin"

	"server_go/pkg/i18n"
)

// 与 NestJS AjaxResult 兼容的响应格式
type Result struct {
	Code    int         `json:"code"`
	Msg     string      `json:"msg"`
	ErrCode string      `json:"errCode,omitempty"`
	Data    interface{} `json:"data,omitempty"`
}

// resultWithData 强制包含 data 字段（即使值为 nil）
type resultWithData struct {
	Code int         `json:"code"`
	Msg  string      `json:"msg"`
	Data interface{} `json:"data"`
}

type PageResult struct {
	Rows  interface{} `json:"rows"`
	Total int64       `json:"total"`
}

func Ok(c *gin.Context, data ...interface{}) {
	if len(data) > 0 {
		c.JSON(http.StatusOK, resultWithData{Code: 200, Msg: "Ok", Data: data[0]})
	} else {
		c.JSON(http.StatusOK, Result{Code: 200, Msg: "Ok"})
	}
}

func Created(c *gin.Context, data ...interface{}) {
	if len(data) > 0 {
		c.JSON(http.StatusCreated, resultWithData{Code: 200, Msg: "Ok", Data: data[0]})
	} else {
		c.JSON(http.StatusCreated, Result{Code: 200, Msg: "Ok"})
	}
}

func OkMsg(c *gin.Context, msg string) {
	c.JSON(http.StatusOK, Result{Code: 200, Msg: msg})
}

func OkPage(c *gin.Context, rows interface{}, total int64) {
	c.JSON(http.StatusOK, resultWithData{
		Code: 200,
		Msg:  "Ok",
		Data: PageResult{Rows: rows, Total: total},
	})
}

type ListResult struct {
	List  interface{} `json:"list"`
	Total int64       `json:"total"`
}

func OkList(c *gin.Context, list interface{}, total int64) {
	c.JSON(http.StatusOK, Result{
		Code: 200,
		Msg:  "Ok",
		Data: ListResult{List: list, Total: total},
	})
}

func Fail(c *gin.Context, msg string) {
	RecordFailure(c, msg, 500)
	c.JSON(http.StatusOK, Result{Code: 500, Msg: msg})
}

func ValidationFailed(c *gin.Context, msg string) {
	c.JSON(http.StatusBadRequest, Result{Code: 400, Msg: msg, ErrCode: "VALIDATION_FAILED"})
}

func FailCode(c *gin.Context, code int, msg string) {
	RecordFailure(c, msg, code)
	c.JSON(http.StatusOK, Result{Code: code, Msg: msg})
}

func FailStatus(c *gin.Context, status int, code int, msg string) {
	c.JSON(status, Result{Code: code, Msg: msg})
}

func Unauthorized(c *gin.Context, msg string) {
	c.JSON(http.StatusOK, Result{Code: 401, Msg: msg})
	c.Abort()
}

func Forbidden(c *gin.Context, msg string) {
	c.JSON(http.StatusOK, Result{Code: 403, Msg: msg})
	c.Abort()
}

// FailBiz 渲染业务异常到信封：msg 按 lang 翻译，带 errCode 语义码，code/HTTP 状态按注册表
// 对齐 NestJS bizError() + AllExceptionsFilter
func FailBiz(c *gin.Context, lang string, e *i18n.BizError) {
	RecordFailure(c, e.Render(lang), e.BodyCode())
	c.JSON(e.HTTPStatus(), Result{Code: e.BodyCode(), Msg: e.Render(lang), ErrCode: e.Code})
}

const FailureKey = "observabilityFailure"

type FailureDiagnostic struct {
	Message      string
	Stack        string
	BusinessCode int
}

func RecordFailure(c *gin.Context, message string, code int) {
	stack := ""
	if code >= 500 {
		stack = string(debug.Stack())
	}
	c.Set(FailureKey, FailureDiagnostic{Message: message, Stack: stack, BusinessCode: code})
}
