package com.qadmin.modules.infra.apilog

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.config.AppProps
import org.springframework.boot.web.servlet.FilterRegistrationBean
import org.springframework.context.annotation.Bean
import org.springframework.context.annotation.Configuration
import org.springframework.core.Ordered

// 注册 API 访问日志过滤器（仅作用于业务前缀 /api-kotlin/*，避免改全局 WebConfig）。
// 优先级置低（在鉴权/限流等过滤器之后），确保 ContentCachingResponseWrapper 包裹整条响应链。
@Configuration
class ApiLogWebConfig {

    @Bean
    fun apiAccessLogFilterRegistration(
        apiLogService: ApiLogService,
        appProps: AppProps,
        mapper: ObjectMapper,
    ): FilterRegistrationBean<ApiAccessLogFilter> {
        val registration = FilterRegistrationBean(ApiAccessLogFilter(apiLogService, appProps, mapper))
        registration.addUrlPatterns("${appProps.apiPrefix}/*")
        registration.order = Ordered.LOWEST_PRECEDENCE
        registration.setName("apiAccessLogFilter")
        return registration
    }
}
