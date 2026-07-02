# server_kotlin（Kotlin 管理后台基座）

qadmin 第四套同构管理后台后端，与 NestJS(`/api`)/Go(`/api-go`)/Rust(`/api-rust`) **共享同一 MySQL + Redis**，作为 worker 一起运行。技术栈 Spring Boot 3 + Kotlin + MyBatis-Plus + Spring Data Redis(Lettuce) + Spring Security + java-jwt + springdoc。

> 与三端对齐：范围 = system / login / monitor 基座；前缀 `/api-kotlin`；开发端口 `9311`。启动即注册到 Redis `qadmin:workers`，与其他后端一起出现在 monitor 的 worker 列表。

## 技术栈

| 层 | 选型 |
|----|------|
| 框架 | Spring Boot 3.3（Kotlin 2.0，JDK 21） |
| ORM / DB | MyBatis-Plus 3.5 + MySQL 8（禁外键，程序关联） |
| 缓存 / 锁 | Spring Data Redis(Lettuce) + 手写 Lua 分布式锁（与三端逐字符一致） |
| 鉴权 | Spring Security + java-jwt（状态化 JWT，每请求查 Redis token） |
| 文档 | springdoc-openapi（手写 `@ApiProperty` 风格注解） |
| 构建 | Gradle（Kotlin DSL，wrapper 已含） |

## 前置依赖

```bash
# 需要 JDK 21（推荐 Temurin/Zulu）。WSL/Ubuntu：
sudo apt install -y openjdk-21-jdk
java -version   # 确认 21
# Gradle 用项目自带 wrapper（首次 ./gradlew 自动下载 Gradle 8.10.2），无需单独装
```

## 本地开发

```bash
cd servers_ref/server_kotlin
# 共享开发库/Redis（仓库根 dev 栈，与 NestJS/Go/Rust 一致）：MySQL 43306 / Redis 46379 / db 0，root 空密码
# 库种子由仓库根 npm run setup 导入（仅 init.sql，发布即全新，无增量迁移）
./gradlew bootRun            # 默认 APP_ENV=development，端口 9311
```

| 入口 | 地址 |
|------|------|
| API | http://localhost:9311/api-kotlin |
| 健康检查 | http://localhost:9311/  与  /api-kotlin/ |
| Swagger UI | http://localhost:9311/api-kotlin/swagger-ui |

默认管理员（共享种子）：`admin` / `admin123`。

> 配置在 `src/main/resources/application-development.yml`（dev 值，对齐仓库根 dev 栈 43306/46379/db0、root 空密码、dev JWT `qadmin-dev-shared-jwt-secret`）。
> 与 NestJS/Go/Rust 共用同一 MySQL+Redis，登录态互通、一起出现在 monitor 的 worker 列表。

## 构建与运行（生产）

```bash
./gradlew bootJar            # 产物 build/libs/qadmin_kotlin.jar
# 生产用环境变量注入（application-production.yml 全部 ${ENV}，缺失即启动失败）
APP_ENV=production \
  SERVER_PORT=9312 DB_HOST=... DB_PORT=3306 DB_DATABASE=qadmin DB_USER=qadmin DB_PASSWORD=*** \
  REDIS_HOST=... REDIS_PORT=6379 REDIS_DB=0 REDIS_PASSWORD=*** \
  JWT_SECRET=*** UPLOAD_PATH=/data/qadmin/shared/uploads FIELD_ENCRYPT_KEY=*** \
  PUBLIC_DOMAIN=https://... IS_OPEN_DOC=false \
  java -jar build/libs/qadmin_kotlin.jar
```

环境通过 `APP_ENV` 选 profile：`development`(默认) / `production` / `production_hk` ...（新增环境加 `application-<env>.yml`）。

## 与三端共存（关键契约，逐字节对齐 Go/Rust）

- **Worker 注册**：`qadmin:workers` Hash，workerId=`kotlin_<hostname>_<pid>`，value `{lang,pid,hostname,startedAt,lastHeartbeat}`；心跳 `qadmin:worker:<id>:heartbeat` TTL30s/每10s 续；snapshot `...:snapshot:{trends,process}` TTL60s；优雅关停清理；僵尸 worker 120s 清理。
- **分布式锁**：`SET NX PX` + 续租/释放两段 Lua（与 `server/src/shared/lua_scripts.ts` 一致）。
- **Cron（接管全部）**：动态定时任务(job 表) + 硬编码 cron(apiLogCleanup / Redis内存采集 / 表大小采集)，均用相同锁 key 与 NestJS/Rust 互斥，全局只跑一次；`DISABLE_CRON=true` 可关停。
- **Redis key**：全部 `qadmin:` 前缀（与 NestJS/Go/Rust 共享同一套 key，登录态互通）。
- **密码**：纯 bcrypt（salt 字段留空），与各端共用 `sys_user` 表。
- **不建表不灌种子**：表结构与初始数据由共享 `server_data/shared/mysql/init.sql` 管理（发布即全新，无增量迁移）。

## Nginx

```nginx
location /api-kotlin/ { proxy_pass http://127.0.0.1:9312/api-kotlin/; }
location /upload/     { proxy_pass http://127.0.0.1:9312/upload/; }
```

## 速查

| 项 | 开发 | 生产 |
|----|------|------|
| 端口 | 9311 | 9312（示例） |
| 前缀 | `/api-kotlin` | `/api-kotlin` |
| 库 | `qadmin_dev`(43306) | `qadmin` |
| Redis | 46379/db0 | env |
| Swagger | 开 | 关（`IS_OPEN_DOC=false`） |
