# server_py

管理后台 Python 基座。FastAPI + SQLAlchemy 2.0(async) + asyncmy + redis.asyncio。

与 `server`(NestJS) / `server_go`(Go) / `server_rust`(Rust) **同构**：同一套管理基座（system / login / monitor），
**共享同一 MySQL + Redis，可同时运行**。每个进程都注册进 Redis `qadmin:workers`，监控页统一展示各语言 worker。

## 运行模型

- 单进程 Tokio 风格的 asyncio worker（uvicorn 单 worker；多实例靠多进程部署，不在进程内 fork）
- worker 标识 `python_{HOSTNAME}_{PID}`，lang=`python`
- 切到 Python 后端走 `/api-py`；NestJS `/api`(前端开发代理 `/dev-api` → `/api`)、Go `/api-go`、Rust `/api-rust`

## 端口

| 环境 | 端口 |
|------|------|
| development | 9511 |
| production | 9512 |
| production_hk | 9513 |

> 与 Nest(3000)/Go(9711)/Rust(9811)/PHP(9911) 错开，可同时起。

## 环境准备

需要 Python 3.11+。依赖见 `pyproject.toml`，请自行安装（我不代跑安装/启动）：

```bash
cd servers_ref/server_py
python -m venv .venv && source .venv/bin/activate
pip install -e .
# 或：pip install fastapi "uvicorn[standard]" "sqlalchemy[asyncio]" asyncmy redis pydantic-settings pyjwt bcrypt python-multipart
```

## 配置

仓库只追踪 `.env.example`。复制为 `.env.<APP_ENV>` 填写真实值（含凭证，git 忽略）：

```bash
cp .env.example .env.development
# 编辑：JWT_SECRET 必须与其它后端一致；DB/REDIS 指向同一开发库，REDIS_DB 序号务必与三套后端相同
```

所有配置项必填，缺失/留空启动直接失败（fail-fast，无代码侧默认回退）。

## 启动

```bash
# 开发（默认读 .env.development）
APP_ENV=development uvicorn app.main:app --reload --host 0.0.0.0 --port 9511

# 生产
APP_ENV=production uvicorn app.main:app --host 0.0.0.0 --port 9512
```

健康检查：`curl http://localhost:9511/` 与 `curl http://localhost:9511/api-py/`。
启动后在任一后端的监控页「Worker」即可看到本进程（lang=python）。

## 目录结构

```
app/
  main.py            # FastAPI 入口 + lifespan(注册 worker) + CORS + 租户中间件 + 异常封装
  core/
    config.py        # pydantic-settings 读 .env.<env>，fail-fast
    response.py      # {code,msg,data} / page / list / ApiException
    security.py      # JWT(HS256, claims userId/pv/sid/tenantId) + bcrypt 密码
    redis_keys.py    # 对齐 sys_redis_keys.ts，所有 key 集中注册
    tenant_context.py# contextvars 租户上下文（对齐 AsyncLocalStorage）
    constants.py     # 元数据键 + 操作日志 businessType
  db/
    base.py          # 声明式 Base + BaseEntity / TenantBaseEntity（无外键关系，程序关联）
    session.py       # 异步引擎 + 会话工厂（client_found_rows 对齐 mysql2）
  infra/
    redis.py         # redis.asyncio 客户端
    worker.py        # worker 注册/心跳/指标快照/僵尸清理（共存核心）
  api/
    health.py        # 健康检查
  libs.py            # 三方库统一导出（jwt/bcrypt/时间）
```

## 进度

- [x] P0 地基（config/response/security/redis_keys/tenant_context/db base）
- [x] P0 worker 注册 + 指标上报 + 优雅关闭
- [x] P0 bootstrap（FastAPI + 健康检查 + CORS + 纯 ASGI 租户中间件）
- [x] P1 鉴权切片（login/logout/captchaImage/check-captcha-required/getInfo/getRouters + JWT 依赖）
- [x] P2 system 全量（user/role/menu/dept/dict/config/post/notice，83 端点）
- [x] P3 monitor 全量（worker/server/cache/database/resource/online/operlog/logininfor，32 端点）
- [x] P4 重模块（tenant/social/mail/sms/notify/sensitive_word/file/api_log）
- [x] P5 工具/业务（gen 代码生成 / job 分布式锁调度 / nav）
- [x] 收尾全量：i18n + 通用上传(/common/upload)+/upload 静态目录；excel 导入导出；头像上传；分页偏好(sys_ui_pref)
- [x] 横切：操作日志/访问日志/错误日志自动记录中间件 + 演示守卫 + repeat_submit 全挂 + 租户读取安全网 + dataScope 数据范围 + api_log 定时清理
- 故意跳过：全局限流(NestJS 权威无)、字段加密(NestJS 有 AES-GCM 基建但零字段启用)、websocket(可选, 默认关 WEBSOCKET_ENABLE)
- 仅剩用户侧：runtime 实跑验证 + social OAuth/mail SMTP/sms 真机联调

目标：全量对齐 NestJS（表名 `sys_*`/`mon_*`、redis key 全 `qadmin:` 前缀、worker 注册 `qadmin:workers`）。
**全部 241 端点已装配、py_compile 全通过、无孤儿路由/无表名冲突/无循环依赖**；每模块经独立 verify agent 复核并修正了真实 bug。
**尚未 runtime 验证**（需装依赖 + 连共享开发库跑一次）。登录态/在线/验证码与 NestJS 直接共享；worker 注册让本进程与 Go/Kotlin/C# 共现于监控页 worker 列表。
job 定时任务用分布式锁（`qadmin:lock:cron:{jobId}:{unixMinute}` SET NX PX90s）多 worker 同分钟只跑一次。

## 验证登录（装好依赖 + .env + 开发库就绪后）

```bash
# 1. 验证码
curl 'http://localhost:9511/api-py/captchaImage' -H 'tenant-id: 0'
# 2. 登录（失败<3 次免验证码）。admin/admin123；多租户开启需带 tenant-id 头(系统租户 0)
curl -X POST 'http://localhost:9511/api-py/login' -H 'Content-Type: application/json' -H 'tenant-id: 0' \
  -d '{"username":"admin","password":"admin123"}'
# -> {"code":200,"msg":"Ok","token":"<jwt>"}（平铺，对齐 NestJS）
# 3. 用 token 取信息/路由
curl 'http://localhost:9511/api-py/getInfo' -H 'Authorization: Bearer <jwt>'
curl 'http://localhost:9511/api-py/getRouters' -H 'Authorization: Bearer <jwt>'
```
