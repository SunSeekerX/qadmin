# qadmin server_java（Java 管理后台基座）

Spring Boot 3 + MyBatis-Plus + MySQL + Redis(Lettuce)。qadmin 第四套同构后端，**全量对齐 NestJS**，作为全功能 API worker 与 NestJS/Go/Rust 共库(MySQL+Redis)共跑——注册进共享 `qadmin:workers`，监控页可见；鉴权/响应/缓存口径跟 NestJS（与生产主力共享会话）。

> 命名对齐三端：服务/jar/systemd 名统一 `qadmin_java`；库开发 `qadmin_dev`、生产 `qadmin`（四套后端共用）。

## 技术栈

| 层 | 选型 |
|----|------|
| 框架 | Spring Boot 3.3（Java 21） |
| ORM / DB | MyBatis-Plus 3.5 + MySQL 8 |
| 缓存 | Spring Data Redis（Lettuce），全程裸字符串 StringRedisTemplate 与三端互通 |
| 鉴权 | 手写 HS256 JWT（兼容任意长度 secret，与 NestJS/Go 互验） |
| 构建 | Maven（多阶段 Docker 镜像，先打 jar 再装进 JRE） |
| 运行 | Docker 容器（生产）/ `mvn spring-boot:run` 或 dev 容器（开发） |

## 端口 / 前缀

| 环境 | 端口 | API 前缀 |
|------|------|----------|
| development | 9411 | `/api-java` |
| production | 9412 | `/api-java` |
| production_hk | 9413 | `/api-java` |

> 端口延续多后端槽位（Kotlin 93xx / Java 94xx / Py 95xx / C# 96xx / Go 97xx / Rust 98xx / PHP 99xx）。Redis **必须**与其它后端同一 db（dev 默认 0，与 NestJS 一致）才能共享会话/worker。

## 本地开发

### 1. 起共享 MySQL + Redis 并灌种子

按 `../../server/README.md` 用 Docker 起 MySQL(43306)/Redis(46379)，仓库根执行一键导库：

```bash
# 在仓库根执行（起容器 + 灌种子，操作全在容器内跑，宿主机只需 Docker）
npm run setup
```

默认管理员：`admin` / `admin123`。

### 2. 启动

```bash
cd servers_ref/server_java
mvn spring-boot:run            # 默认 APP_ENV=development，读 application-development.yml
# 或打包后运行
mvn -DskipTests clean package
java -jar target/qadmin-server-java.jar
```

启动后：

| 入口 | 地址 |
|------|------|
| 健康检查 | http://localhost:9411/ |
| API | http://localhost:9411/api-java |

启动即注册为 worker（`qadmin:workers` hash，lang=java），监控页可见。

### 3. 关键环境变量（dev 有兜底，生产必填）

```dotenv
APP_ENV=development
SERVER_PORT=9411
API_GLOBAL_PREFIX=/api-java
JWT_SECRET=                 # 必须与其它后端相同；dev 兜底 "qadmin-dev-shared-jwt-secret"（同 NestJS）
TOKEN_PERIOD=86400
DB_HOST=127.0.0.1 DB_PORT=43306 DB_DATABASE=qadmin_dev DB_USER=root DB_PASSWORD=
REDIS_HOST=127.0.0.1 REDIS_PORT=46379 REDIS_DB=0 REDIS_PASSWORD=
UPLOAD_PATH=../../server_data/shared/uploads
TENANT_ENABLE=true
```

## 生产部署（Docker 镜像）

Java 沿用本目录 Jenkinsfile/deploy.sh 的 Docker 发布链。生产镜像由多阶段 `Dockerfile` 构建（Maven 打 jar → temurin JRE 运行，非 root + HEALTHCHECK）。

```bash
# 首次：把 .env.production.example 复制为 .env.production 填真实值，放到目标机 /data/docker/qadmin/java/
# Jenkins（servers_ref/server_java/Jenkinsfile，SSH configName us_1）自动构建镜像、传输、调 deploy.sh 发布；
# 或手动在目标机执行（image=加载预构建镜像，source=目标机 docker build）：
bash deploy.sh qadmin_java <tag> production image
```

容器名按 env：`qadmin_java`（:9412）/ `qadmin_java_hk`（:9413）。`--network=host`、`--env-file .env.<env>` 注入密钥、挂载 `shared/uploads`；健康检查 `curl -sf http://localhost:<port>/`，失败自动回滚上一版本。

## 与三端共存契约（不可改）

- 鉴权/会话/配置/字典 Redis key 全部 `qadmin:` 全前缀（`qadmin:admin:token:` / `qadmin:sys:config:` / `qadmin:sys:dict:`），逐字对齐 NestJS `sys_redis_keys.ts`；worker key 同样 `qadmin:`（共享 `qadmin:workers`）。
- 响应扁平 `{code,msg,...}`，分页根层 `rows/total`，登录根层 `token`，成功 msg `"Ok"`，业务失败 HTTP200+code500，会话过期 HTTP200/401+code401。
- JWT HS256 claims `{userId,pv,sid,tenantId}`，secret/db 号四端一致。密码纯 bcrypt（salt 字段留空）。
- 时间 DB 存 UTC，输出 UTC ISO 带 Z。启动不做 DDL/种子（共用 `../../server_data/shared/mysql/init.sql`）。

> 多语言同构后端：见 `../../server`(NestJS,权威) / `../../server_go` / `../../server_rust`。
