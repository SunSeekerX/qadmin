package com.qadmin.common

import org.springframework.core.MethodParameter
import org.springframework.http.MediaType
import org.springframework.http.converter.HttpMessageConverter
import org.springframework.http.converter.json.MappingJackson2HttpMessageConverter
import org.springframework.http.server.ServerHttpRequest
import org.springframework.http.server.ServerHttpResponse
import org.springframework.web.bind.annotation.RestControllerAdvice
import org.springframework.web.servlet.mvc.method.annotation.ResponseBodyAdvice

// 统一响应封装（对齐 NestJS ReponseTransformInterceptor）：
// 控制器返回原始 payload，这里包成 AjaxResult；@Keep 或已是结果 Map(含 code) 时原样返回。
// 仅作用于 JSON 转换器，String/二进制流不受影响。
@RestControllerAdvice
class ResponseWrapAdvice : ResponseBodyAdvice<Any> {

    override fun supports(returnType: MethodParameter, converterType: Class<out HttpMessageConverter<*>>): Boolean =
        MappingJackson2HttpMessageConverter::class.java.isAssignableFrom(converterType)

    override fun beforeBodyWrite(
        body: Any?,
        returnType: MethodParameter,
        selectedContentType: MediaType,
        selectedConverterType: Class<out HttpMessageConverter<*>>,
        request: ServerHttpRequest,
        response: ServerHttpResponse,
    ): Any? {
        if (returnType.hasMethodAnnotation(Keep::class.java) ||
            returnType.containingClass.isAnnotationPresent(Keep::class.java)
        ) return body
        if (body is Map<*, *> && body.containsKey("code")) return body
        return AjaxResult.success(body)
    }
}
