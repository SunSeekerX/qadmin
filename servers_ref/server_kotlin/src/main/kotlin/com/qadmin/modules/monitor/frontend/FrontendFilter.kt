package com.qadmin.modules.monitor.frontend

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.config.AppProps
import jakarta.servlet.FilterChain
import jakarta.servlet.http.HttpServletRequest
import jakarta.servlet.http.HttpServletResponse
import org.springframework.core.Ordered
import org.springframework.core.annotation.Order
import org.springframework.stereotype.Component
import org.springframework.web.filter.OncePerRequestFilter

@Component @Order(Ordered.HIGHEST_PRECEDENCE + 5)
class FrontendFilter(service: FrontendService, props: AppProps, private val mapper: ObjectMapper) : OncePerRequestFilter() {
    private val engine = service.engine
    private val path = props.apiPrefix + "/monitor/frontend/events"
    override fun doFilterInternal(request: HttpServletRequest, response: HttpServletResponse, chain: FilterChain) {
        if (request.requestURI != path || request.method !in listOf("POST", "OPTIONS")) { chain.doFilter(request,response); return }
        try {
            val origin=request.getHeader("Origin") ?: ""
            val own=FrontendEngine.requestOrigin(request)
            if (!engine.allowed(engine.config(false),null,origin,own)) throw FrontendEngine.Failure(403,"来源未开启采集")
            response.setHeader("Access-Control-Allow-Origin",origin); response.setHeader("Vary","Origin")
            response.setHeader("Access-Control-Allow-Methods","POST, OPTIONS");response.setHeader("Access-Control-Allow-Headers","Content-Type");response.setHeader("Access-Control-Max-Age","600")
            if (request.method=="OPTIONS") { response.status=204;return }
            if (!engine.rate(FrontendEngine.clientIp(request))) throw FrontendEngine.Failure(429,"采集频率超限")
            if (!request.contentType.orEmpty().substringBefore(';').trim().equals("application/json",true)) throw FrontendEngine.Failure(415,"仅支持JSON")
            val bytes=request.inputStream.readNBytes(65537)
            if(bytes.size>65536) throw FrontendEngine.Failure(413,"上报超过64KiB")
            val result=engine.ingest(engine.parse(bytes.toString(Charsets.UTF_8)),origin,own)
            response.contentType="application/json;charset=UTF-8";mapper.writeValue(response.writer,mapOf("code" to 200,"msg" to "Ok","data" to result))
        } catch(error: FrontendEngine.Failure) {
            response.status=error.status;response.contentType="application/json;charset=UTF-8";mapper.writeValue(response.writer,mapOf("code" to error.status,"msg" to error.message))
        } catch(error: Exception) {
            logger.error("Frontend telemetry ingestion failed",error);response.status=503;response.contentType="application/json;charset=UTF-8";mapper.writeValue(response.writer,mapOf("code" to 503,"msg" to "性能采集暂不可用"))
        }
    }
}
