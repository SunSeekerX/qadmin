package com.qadmin

import org.mybatis.spring.annotation.MapperScan
import org.springframework.boot.autoconfigure.SpringBootApplication
import org.springframework.boot.context.properties.ConfigurationPropertiesScan
import org.springframework.boot.runApplication
import org.springframework.scheduling.annotation.EnableScheduling

// qadmin 第四套同构管理基座（Kotlin/Spring Boot）
// 与 NestJS(/api)/Go(/api-go)/Rust(/api-rust) 共享同一 MySQL + Redis，前缀 /api-kotlin
// 启动即注册为 worker（qadmin:workers），与其他后端一起出现在 monitor 的 worker 列表
@SpringBootApplication
@EnableScheduling
@ConfigurationPropertiesScan("com.qadmin.config")
@MapperScan(basePackages = ["com.qadmin.modules"], annotationClass = org.apache.ibatis.annotations.Mapper::class)
class QadminApplication

fun main(args: Array<String>) {
    runApplication<QadminApplication>(*args)
}
