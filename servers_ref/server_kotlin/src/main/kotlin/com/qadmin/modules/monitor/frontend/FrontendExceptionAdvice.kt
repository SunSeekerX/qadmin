package com.qadmin.modules.monitor.frontend
import org.springframework.core.annotation.Order
import org.springframework.http.ResponseEntity
import org.springframework.web.bind.annotation.*
@RestControllerAdvice @Order(-100)
class FrontendExceptionAdvice {
    @ExceptionHandler(FrontendEngine.Failure::class)
    fun invalid(error: FrontendEngine.Failure): ResponseEntity<*> = ResponseEntity.status(error.status).body(mapOf("code" to error.status,"msg" to error.message))
}
