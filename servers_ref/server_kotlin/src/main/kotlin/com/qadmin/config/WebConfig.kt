package com.qadmin.config

import com.qadmin.security.DemoEnvInterceptor
import com.qadmin.security.LocaleInterceptor
import com.qadmin.security.ThrottleInterceptor
import org.springframework.context.annotation.Configuration
import org.springframework.web.servlet.config.annotation.CorsRegistry
import org.springframework.web.servlet.config.annotation.InterceptorRegistry
import org.springframework.web.servlet.config.annotation.PathMatchConfigurer
import org.springframework.web.servlet.config.annotation.ResourceHandlerRegistry
import org.springframework.web.servlet.config.annotation.WebMvcConfigurer
import java.io.File

// 全局路由前缀（仅 com.qadmin.modules 下的控制器，对齐 Go 的 api group /api-go）；
// 静态上传目录 /upload；CORS 全开（对齐 NestJS main.ts）；演示环境写操作拦截。
@Configuration
class WebConfig(
    private val appProps: AppProps,
    private val localeInterceptor: LocaleInterceptor,
    private val demoEnvInterceptor: DemoEnvInterceptor,
    private val throttleInterceptor: ThrottleInterceptor,
) : WebMvcConfigurer {

    // 按注册顺序执行 preHandle（afterCompletion 逆序）：locale 协商最先（保证后续拦截器/控制器/切面异常按当前语言渲染）
    override fun addInterceptors(registry: InterceptorRegistry) {
        registry.addInterceptor(localeInterceptor).addPathPatterns("/**")
        registry.addInterceptor(throttleInterceptor).addPathPatterns("/**")
        registry.addInterceptor(demoEnvInterceptor).addPathPatterns("/**")
    }

    override fun configurePathMatch(configurer: PathMatchConfigurer) {
        configurer.addPathPrefix(appProps.apiPrefix) { it.packageName.startsWith("com.qadmin.modules") }
    }

    override fun addResourceHandlers(registry: ResourceHandlerRegistry) {
        val abs = File(appProps.uploadPath).absolutePath
        registry.addResourceHandler("/upload/**").addResourceLocations("file:$abs/")
    }

    override fun addCorsMappings(registry: CorsRegistry) {
        registry.addMapping("/**")
            .allowedOriginPatterns("*")
            .allowedMethods("*")
            .allowedHeaders("*")
            .allowCredentials(true)
            .maxAge(3600)
    }
}
