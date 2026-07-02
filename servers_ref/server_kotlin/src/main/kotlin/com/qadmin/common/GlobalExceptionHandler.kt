package com.qadmin.common

import com.qadmin.shared.ClickHouseUnavailableException
import org.slf4j.LoggerFactory
import org.springframework.http.HttpStatus
import org.springframework.http.ResponseEntity
import org.springframework.validation.BindException
import org.springframework.web.bind.MethodArgumentNotValidException
import org.springframework.web.bind.annotation.ExceptionHandler
import org.springframework.web.bind.annotation.RestControllerAdvice
import jakarta.validation.ConstraintViolationException

// 全局异常处理（对齐 NestJS AllExceptionsFilter）：
// 业务异常 ApiException → HTTP 200 + body.code(401/500)；参数校验 → HTTP 400；其它 → HTTP 500。
// 所有异常打印完整堆栈（项目规则：禁止只打 message 或静默吞掉）。
@RestControllerAdvice
class GlobalExceptionHandler {
    private val log = LoggerFactory.getLogger(javaClass)

    @ExceptionHandler(ApiException::class)
    fun handleApi(e: ApiException): ResponseEntity<Any> {
        log.warn("[ApiException] code={} bizCode={} msg={}", e.code, e.bizCode, e.message)
        // msg 已渲染好（bizError 用 translate 按当前 locale 渲染）；bizCode 非空才带 errCode 字段
        return ResponseEntity.ok(AjaxResult.error(e.message ?: "Fail", e.code, e.bizCode))
    }

    @ExceptionHandler(MethodArgumentNotValidException::class)
    fun handleValid(e: MethodArgumentNotValidException): ResponseEntity<Any> {
        val msg = e.bindingResult.fieldErrors.firstOrNull()?.defaultMessage ?: "参数校验失败"
        return ResponseEntity.badRequest().body(AjaxResult.error(msg, 400, "VALIDATION_FAILED"))
    }

    @ExceptionHandler(BindException::class)
    fun handleBind(e: BindException): ResponseEntity<Any> {
        val msg = e.bindingResult.fieldErrors.firstOrNull()?.defaultMessage ?: "参数校验失败"
        return ResponseEntity.badRequest().body(AjaxResult.error(msg, 400, "VALIDATION_FAILED"))
    }

    @ExceptionHandler(ConstraintViolationException::class)
    fun handleConstraint(e: ConstraintViolationException): ResponseEntity<Any> {
        val msg = e.constraintViolations.firstOrNull()?.message ?: "参数校验失败"
        return ResponseEntity.badRequest().body(AjaxResult.error(msg, 400, "VALIDATION_FAILED"))
    }

    // CH(统计/分析)不可用 → 真实 HTTP 503（对齐 NestJS ClickHouseUnavailableException），
    // 让监控/前端按状态码识别失败，不伪装成 200/空/0
    @ExceptionHandler(ClickHouseUnavailableException::class)
    fun handleChUnavailable(e: ClickHouseUnavailableException): ResponseEntity<Any> {
        log.warn("[ClickHouseUnavailable] {}", e.message)
        return ResponseEntity.status(HttpStatus.SERVICE_UNAVAILABLE).body(AjaxResult.error(e.message ?: "统计数据暂不可用，请稍后重试", 503))
    }

    @ExceptionHandler(Exception::class)
    fun handleOther(e: Exception): ResponseEntity<Any> {
        log.error("未处理异常", e)
        return ResponseEntity.status(500).body(AjaxResult.error(e.message ?: "系统错误", 500))
    }
}
