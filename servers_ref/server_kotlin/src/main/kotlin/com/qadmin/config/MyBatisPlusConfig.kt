package com.qadmin.config

import com.baomidou.mybatisplus.annotation.DbType
import com.baomidou.mybatisplus.core.handlers.MetaObjectHandler
import com.baomidou.mybatisplus.extension.plugins.MybatisPlusInterceptor
import com.baomidou.mybatisplus.extension.plugins.inner.PaginationInnerInterceptor
import com.baomidou.mybatisplus.extension.plugins.inner.TenantLineInnerInterceptor
import com.qadmin.common.UserContext
import org.apache.ibatis.reflection.MetaObject
import org.springframework.context.annotation.Bean
import org.springframework.context.annotation.Configuration
import java.time.LocalDateTime
import java.time.ZoneOffset

// MyBatis-Plus：分页插件；审计列由代码侧填充(UTC)，不依赖 DB 默认值。
// 无乐观锁：NestJS base_entity 已移除 version 列（人工决策 2026-06-21），init.sql 无此列。
@Configuration
class MyBatisPlusConfig {

    @Bean
    fun mybatisPlusInterceptor(): MybatisPlusInterceptor {
        val interceptor = MybatisPlusInterceptor()
        // 租户隔离须在分页之前（MP 要求多租户拦截器排在分页拦截器前，否则 count 不带 tenant 条件）
        interceptor.addInnerInterceptor(TenantLineInnerInterceptor(TenantLineConfig.handler))
        interceptor.addInnerInterceptor(PaginationInnerInterceptor(DbType.MYSQL))
        return interceptor
    }

    @Bean
    fun auditMetaHandler(): MetaObjectHandler = object : MetaObjectHandler {
        override fun insertFill(metaObject: MetaObject) {
            val now = LocalDateTime.now(ZoneOffset.UTC)
            val by = UserContext.get()?.userName ?: ""
            strictInsertFill(metaObject, "createTime", LocalDateTime::class.java, now)
            strictInsertFill(metaObject, "updateTime", LocalDateTime::class.java, now)
            strictInsertFill(metaObject, "createBy", String::class.java, by)
            strictInsertFill(metaObject, "updateBy", String::class.java, by)
        }

        override fun updateFill(metaObject: MetaObject) {
            strictUpdateFill(metaObject, "updateTime", LocalDateTime::class.java, LocalDateTime.now(ZoneOffset.UTC))
            UserContext.get()?.userName?.let { strictUpdateFill(metaObject, "updateBy", String::class.java, it) }
        }
    }
}
