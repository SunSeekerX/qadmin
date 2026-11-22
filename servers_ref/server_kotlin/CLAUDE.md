# CLAUDE.md - server_kotlin

## 项目概述

Kotlin 版系统管理后台后端（qadmin 第四套同构基座）。Spring Boot 3 + Kotlin + MyBatis-Plus + Lettuce + Spring Security。
范围 system/login/monitor，与 NestJS/Go/Rust 共库共 Redis 部署，前缀 /api-kotlin，开发端口 9311。

开始工作前先读根 CLAUDE.md（技术约束）。

## 分层

- config/ env 绑定(AppProps) + MyBatis-Plus(分页/乐观锁/审计填充) + Web(全局前缀/静态/CORS/演示拦截) + Swagger
- common/ 响应封装(AjaxResult 平铺) / 异常(ApiException) / 注解 / BaseEntity / 分页 / Crypto(bcrypt+nanoid) / 登录上下文
- shared/ RedisKeys(Schema Registry, qadmin: 前缀) / LuaScripts(锁 Lua) / DistributedLock / WorkerRegistry(注册+心跳+快照) / WorkerMetrics(/proc 口径)
- security/ JwtService / AuthValidator(状态化校验) / JwtAuthFilter / SecurityConfig / 权限·防重·数据权限切面 / 演示拦截
- modules/ system(user/role/menu/dept/post/dict/config/notice/uipref) · monitor(online/log/job/server/database/cache/worker) · login · common/upload

## 关键约定（务必遵守）

- 响应：控制器返回原始 payload(Any?)，ResponseWrapAdvice 自动包裹。列表 AjaxResult.page(rows,total)(平铺 rows/total)；单对象 DataObj.create(x)(包到 data)；多字段平铺用 Map；错误 throw ApiException(msg,500/401)。
- Redis key 一律 RedisKeys.*，禁硬编码；分布式锁 DistributedLock.withLock；新增 key 先在 RedisKeys 注册。
- 实体继承 BaseEntity（日志表除外）；审计列由 MetaObjectHandler 自动填(UTC)，禁手设 create_time/update_time/version；日志表时间手设 LocalDateTime.now(ZoneOffset.UTC)。
- 禁外键/禁 ORM 关系：多对多走 modules/system/RelationMapper（程序关联，中间表 sys_user_role/sys_role_menu/sys_role_dept/sys_user_post，列 snake_case）。表名逐字对齐 init.sql 的 sys_/mon_ 前缀（实体 @TableName("sys_user") 等）。
- 密码 Crypto.hashBcrypt(明文) / Crypto.checkBcrypt(明文,hash) = bcrypt，与各端共用 sys_user 表，salt 列留空。
- 启动禁 DDL/种子（交给共享 init.sql）。Cron 抢锁用与 NestJS/Rust 相同锁 key 字面量保证全局只跑一次。
- 本地依赖安装、编译、构建和测试遵循根 AGENTS.md“Windows 宿主机开发验证偏好”：直接使用 Windows 宿主机 JDK/Gradle 与 Windows 依赖、缓存，所需工具及依赖可在宿主机安装后执行。

## 共存契约

worker 注册/心跳/快照、分布式锁 Lua、Redis key 前缀、密码哈希、cron 抢锁——均逐字节对齐 Go/Rust。详见 README「与三端共存」。
