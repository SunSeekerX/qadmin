package com.qadmin.config

import io.swagger.v3.oas.models.Components
import io.swagger.v3.oas.models.OpenAPI
import io.swagger.v3.oas.models.info.Info
import io.swagger.v3.oas.models.security.SecurityRequirement
import io.swagger.v3.oas.models.security.SecurityScheme
import org.springframework.context.annotation.Bean
import org.springframework.context.annotation.Configuration

// Swagger / OpenAPI：Bearer JWT 鉴权（手写注解，不依赖 CLI 插件）
@Configuration
class OpenApiConfig {
    @Bean
    fun openAPI(): OpenAPI {
        val scheme = "bearer-jwt"
        return OpenAPI()
            .info(Info().title("qadmin Kotlin API").version("0.1.0").description("qadmin 第四套同构管理基座（Kotlin/Spring Boot）"))
            .components(
                Components().addSecuritySchemes(
                    scheme,
                    SecurityScheme().type(SecurityScheme.Type.HTTP).scheme("bearer").bearerFormat("JWT"),
                ),
            )
            .addSecurityItem(SecurityRequirement().addList(scheme))
    }
}
