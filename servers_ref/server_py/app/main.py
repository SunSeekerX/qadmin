# FastAPI 应用入口：与 Nest/Go/Rust 同构的独立服务，启动即注册为 worker
from contextlib import asynccontextmanager

from fastapi import FastAPI, Request
from fastapi.exceptions import RequestValidationError
from fastapi.middleware.cors import CORSMiddleware
from starlette.exceptions import HTTPException as StarletteHTTPException
from fastapi.responses import JSONResponse
from fastapi.staticfiles import StaticFiles

from app.api import health
from app.common import i18n
from app.common.request_middleware import RequestLogMiddleware
from app.common.tenant_guard import register_tenant_guard
from app.core import tenant_context
from app.core.config import settings
from app.core.response import ApiException, ClickHouseUnavailable, api_exception_http_status
from app.db.session import engine
from app.infra import clickhouse, worker
from app.infra.redis import redis
from app.libs import utc_now
from app.log import get_logger
from app.modules.login import login_router
from app.modules.monitor import (
    frontend_router,
    mon_cache_router,
    mon_clickhouse_router,
    mon_dashboard_router,
    mon_database_router,
    mon_diag_profile_bus,
    mon_diag_router,
    mon_diagnostics_router,
    mon_log_router,
    mon_online_router,
    mon_resource_router,
    mon_server_router,
    mon_worker_router,
    mon_worker_stream,
)
from app.modules.system import (
    config_router,
    dept_router,
    dict_router,
    mail_router,
    menu_router,
    notice_router,
    notify_router,
    post_router,
    role_router,
    sensitive_word_router,
    sms_router,
    social_router,
    tenant_router,
    user_router,
)
from app.modules.infra.file import file_router
from app.modules.infra.api_log import api_log_router
from app.modules.infra import websocket_service
from app.modules.monitor.job import job_router, job_scheduler
from app.modules.infra.api_log import api_log_cleanup
from app.modules.tool.gen import gen_router
from app.modules.system import i18n_router
from app.modules.common import upload_router
from app.biz.nav import nav_router
from app.biz.isay import isay_router
from app.biz.proxy_pool import proxy_health_cron, proxy_router, proxy_stats_buffer, proxy_stress


@asynccontextmanager
async def lifespan(app: FastAPI):
    # 启动：注册 worker + 后台心跳/采样（依赖 Redis，连不上直接 fail-fast）
    await worker.start()
    # 启动 ClickHouse 探活（弱依赖：连不上不阻塞启动，后台 30s 重试；未就绪期间相关端点降级 503）
    await clickhouse.start()
    await frontend_router.service.start()
    # 启动 CPU 采样指令总线订阅（跨 worker 性能诊断，收到指令采样写回 result key）
    await mon_diag_profile_bus.start()
    # 启动 WebSocket 推送（可选，WEBSOCKET_ENABLE=true 时记录事件循环并订阅 notify 事件）
    if settings.websocket_enable:
        websocket_service.start()
        get_logger("WebSocket").info("原生 ws 已挂载于 /ws")
    # 启动定时任务调度器（分布式锁，多 worker 同分钟只跑一次）
    if not settings.disable_cron:
        await job_scheduler.start()
    # 启动 API 日志定时清理（分布式锁，多 worker 互斥）
    if not settings.disable_cron:
        await api_log_cleanup.start()
    # 启动代理池健康检查调度（分布式锁 leader，多 worker 同窗口只一个执行）
    if not settings.disable_cron:
        await proxy_health_cron.start()
    # 启动代理统计 CH flush 循环（per-worker 本地 buffer，各 worker flush 自己的）
    # 不受 disable_cron 控制——手动健康检查/质量检查在任意 worker 都会产生本地 buffer 日志，必须 flush（对齐 NestJS：flush 是独立 @Cron）
    await proxy_stats_buffer.start()
    # 启动 Banner（对齐 llysc/Go/Rust 多行彩色格式）
    _print_banner()
    yield
    # 关闭：停清理、停调度器、注销 worker、释放连接
    await mon_worker_stream.feed.stop()
    # flush 循环先停再同步 drain（不受 disable_cron 控制，与启动对称）
    await proxy_stats_buffer.stop()
    await proxy_stats_buffer.drain()
    if not settings.disable_cron:
        await proxy_health_cron.stop()
        await api_log_cleanup.stop()
        await job_scheduler.stop()
    # 取消本端运行中的压测任务并广播停止
    await proxy_stress.shutdown()
    await mon_diag_profile_bus.stop()
    await frontend_router.service.stop()
    await clickhouse.stop()
    await worker.stop()
    await engine.dispose()
    await redis.aclose()


# 租户上下文中间件（纯 ASGI，保证 contextvar 与端点同任务可见；BaseHTTPMiddleware 会跨任务丢失）
# 对齐 NestJS tenant.middleware：从 tenant-id 头取号建立可变上下文，供 JWT 鉴权回填
class TenantASGIMiddleware:
    def __init__(self, app):
        self.app = app

    async def __call__(self, scope, receive, send):
        if scope["type"] != "http":
            return await self.app(scope, receive, send)
        if not tenant_context.is_enabled():
            with tenant_context.with_store(0):
                tenant_context.set_ignore(True)
                return await self.app(scope, receive, send)
        raw = dict(scope["headers"]).get(b"tenant-id")
        tenant_id = None
        if raw is not None:
            try:
                tenant_id = int(raw.decode())
            except ValueError:
                tenant_id = None
        with tenant_context.with_store(tenant_id):
            return await self.app(scope, receive, send)


# i18n 语言上下文中间件（纯 ASGI，保证 contextvar 与端点同任务可见；BaseHTTPMiddleware 会跨任务丢失）
# 对齐 NestJS I18nMiddleware：按 Accept-Language 协商语言并贯穿请求链路，供 t()/bizError 渲染 msg
class I18nASGIMiddleware:
    def __init__(self, app):
        self.app = app

    async def __call__(self, scope, receive, send):
        if scope["type"] != "http":
            return await self.app(scope, receive, send)
        raw = dict(scope["headers"]).get(b"accept-language")
        accept_language = raw.decode("latin-1", "ignore") if raw else ""
        token = i18n.set_lang(i18n.negotiate_lang(accept_language))
        try:
            return await self.app(scope, receive, send)
        finally:
            i18n.reset_lang(token)


# docs/openapi 挂在 /api-py 前缀下（对齐 php/kotlin/cs 的 /api-xxx/swagger 模式，复用前端 /api-py 代理；nest 走根 /swagger-ui 例外）
app = FastAPI(
    title="qadmin-py",
    docs_url=f"{settings.api_global_prefix}/swagger-ui" if settings.is_open_doc else None,
    redoc_url=f"{settings.api_global_prefix}/redoc" if settings.is_open_doc else None,
    openapi_url=f"{settings.api_global_prefix}/openapi.json" if settings.is_open_doc else None,
    lifespan=lifespan,
)

# 中间件顺序(add 越晚越外层)：CORS(最外) > i18n 语言 > 请求日志 > 租户(最内贴近 app)
app.add_middleware(TenantASGIMiddleware)
app.add_middleware(RequestLogMiddleware)
app.add_middleware(I18nASGIMiddleware)
app.add_middleware(
    CORSMiddleware,
    allow_origins=["*"],
    allow_credentials=True,
    allow_methods=["*"],
    allow_headers=["*"],
)
app.add_middleware(frontend_router.FrontendCollectorMiddleware,prefix=settings.api_global_prefix)

# 上传目录静态服务（对齐 NestJS useStaticAssets(uploadPath,{prefix:'/upload'})；三套后端共用 server_data/shared/uploads）
app.mount("/upload", StaticFiles(directory=settings.upload_path, check_dir=False), name="upload")


# 业务异常 -> {code, msg, errCode?}（HTTP 状态对齐 NestJS ApiException：401/默认500 走 HTTP200，显式 403/400 走对应码；errCode 仅有值时出现）
@app.exception_handler(ApiException)
async def api_exception_handler(request: Request, exc: ApiException):
    content = {"code": exc.code, "msg": exc.msg}
    if exc.err_code:
        content["errCode"] = exc.err_code
    return JSONResponse(status_code=api_exception_http_status(exc.code), content=content)


# ClickHouse 不可用 -> HTTP 503 {code:503,msg}（对齐 NestJS filter：CH 是弱依赖，按状态码识别失败，不伪装成 200/空/0）
@app.exception_handler(ClickHouseUnavailable)
async def clickhouse_unavailable_handler(request: Request, exc: ClickHouseUnavailable):
    return JSONResponse(status_code=503, content={"code": 503, "msg": exc.msg})


# 请求校验失败 -> HTTP 400 {code:400,msg,errCode:VALIDATION_FAILED}
# FastAPI/pydantic 默认对校验失败返回 HTTP 422，但跨后端契约以 NestJS ValidationPipe 为准（HTTP 400 + errCode=VALIDATION_FAILED）
# 首条错误按业务语言渲染通用文案（对齐 NestJS：DTO 未显式 message 时走 common.validation_failed 兜底）
@app.exception_handler(RequestValidationError)
async def validation_exception_handler(request: Request, exc: RequestValidationError):
    return JSONResponse(
        status_code=400,
        content={"code": 400, "msg": i18n.t("common.validation_failed"), "errCode": "VALIDATION_FAILED"},
    )


# 路由未命中(404) / method 不匹配(405) 等 Starlette HTTPException -> {code:status, msg} 信封
# 对齐 NestJS 全局异常过滤器：404 返回 {code:404, msg:"Cannot GET /..."}，不暴露 FastAPI 原生 {"detail":...}
@app.exception_handler(StarletteHTTPException)
async def http_exception_handler(request: Request, exc: StarletteHTTPException):
    status = exc.status_code
    # 405(method 不匹配) 对齐 NestJS 归一为 404（前端切换器/契约按 notFound 判定）
    if status == 405:
        status = 404
    if status == 404:
        msg = f"Cannot {request.method} {request.url.path}"
    else:
        msg = exc.detail if isinstance(exc.detail, str) else str(exc.detail)
    return JSONResponse(status_code=status, content={"code": status, "msg": msg})


# 根健康检查
@app.get("/")
async def health_root():
    now = utc_now()
    server_time = now.strftime("%Y-%m-%dT%H:%M:%S.") + f"{now.microsecond // 1000:03d}Z"
    return {"code": 200, "msg": "Ok", "data": {"serverTime": server_time}}


# 业务路由挂载在全局前缀下（/api-py）
_prefix = settings.api_global_prefix
app.include_router(health.router, prefix=_prefix)
app.include_router(login_router.router, prefix=_prefix)
# config/dict 路由自带 /system/... 绝对路径；notice/post 用相对路径需补子前缀
app.include_router(config_router.router, prefix=_prefix)
app.include_router(dict_router.router, prefix=_prefix)
app.include_router(menu_router.router, prefix=_prefix)
app.include_router(dept_router.router, prefix=_prefix)
app.include_router(role_router.router, prefix=_prefix)
app.include_router(user_router.router, prefix=_prefix)
app.include_router(notice_router.router, prefix=f"{_prefix}/system/notice")
app.include_router(post_router.router, prefix=f"{_prefix}/system/post")
# monitor 路由均自带 /monitor/... 绝对路径，挂在全局前缀下
app.include_router(mon_dashboard_router.router, prefix=_prefix)
app.include_router(frontend_router.router, prefix=_prefix)
app.include_router(mon_server_router.router, prefix=_prefix)
app.include_router(mon_cache_router.router, prefix=_prefix)
app.include_router(mon_clickhouse_router.router, prefix=_prefix)
app.include_router(mon_database_router.router, prefix=_prefix)
app.include_router(mon_resource_router.router, prefix=_prefix)
app.include_router(mon_worker_router.router, prefix=_prefix)
app.include_router(mon_online_router.router, prefix=_prefix)
app.include_router(mon_log_router.router, prefix=_prefix)
# 性能诊断：管理端(JWT+权限) + 公开通道(diag-key 头鉴权，env 默认关→404)，均自带绝对路径
app.include_router(mon_diagnostics_router.router, prefix=_prefix)
app.include_router(mon_diag_router.router, prefix=_prefix)
# P4 重模块路由均自带绝对路径(/system/... 或 /infra/...)，挂在全局前缀下
app.include_router(tenant_router.router, prefix=_prefix)
app.include_router(social_router.router, prefix=_prefix)
app.include_router(mail_router.router, prefix=_prefix)
app.include_router(sms_router.router, prefix=_prefix)
app.include_router(notify_router.router, prefix=_prefix)
app.include_router(sensitive_word_router.router, prefix=_prefix)
app.include_router(file_router.router, prefix=_prefix)
app.include_router(api_log_router.router, prefix=_prefix)
# nav 业务示例路由自带 /nav/... 绝对路径，挂在全局前缀下（对齐 NestJS NavModule 注册）
app.include_router(nav_router.router, prefix=_prefix)
# isay 随言业务路由自带 /isay/... 绝对路径，挂在全局前缀下（对齐 NestJS IsayModule 注册）
app.include_router(isay_router.router, prefix=_prefix)
# proxy_pool 代理池业务路由自带 /proxy/... 绝对路径，挂在全局前缀下（对齐 NestJS ProxyPoolModule 注册）
app.include_router(proxy_router.router, prefix=_prefix)
# P5 工具/业务路由：job(定时任务)/gen(代码生成) 均绝对路径
app.include_router(job_router.router, prefix=_prefix)
app.include_router(gen_router.router, prefix=_prefix)
# 补齐：i18n 国际化(公开) + 通用文件上传
app.include_router(i18n_router.router, prefix=_prefix)
app.include_router(upload_router.router, prefix=_prefix)
# WebSocket 推送端点挂在根路径 /ws（不带 api 前缀，对齐 NestJS path:'/ws'）
# 仅 WEBSOCKET_ENABLE=true 时才挂载暴露（对齐 NestJS 仅 env.websocketEnable 时 init /ws）；关闭时端点不存在(404)
if settings.websocket_enable:
    app.include_router(websocket_service.router)

# 注册租户读取安全网（此时所有 TenantBaseEntity 子类已随各路由 import 完成）
register_tenant_guard()


def _print_banner():
    import os
    from datetime import datetime, timezone
    from app.libs import BIZ_TZ, format_biz_time
    from app.core.config import APP_ENV

    pid = os.getpid()
    port = settings.server_port
    prefix = settings.api_global_prefix
    local_ip = _get_local_ip()
    biz_time = format_biz_time(datetime.now(timezone.utc))

    print()
    print(f"     \033[36m[PID {pid}] App running at:\033[0m")
    print(f"     - APP_ENV:  \033[32m{APP_ENV}\033[0m")
    print(f"     - Locale:   \033[32m{datetime.now()}\033[0m")
    print(f"     - 业务时区: \033[33m{biz_time}\033[0m")
    print(f"     - Local:    \033[32mhttp://localhost:{port}{prefix}/\033[0m")
    print(f"     - Network:  \033[32mhttp://{local_ip}:{port}{prefix}/\033[0m")
    print()


def _get_local_ip():
    import socket
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        ip = s.getsockname()[0]
        s.close()
        return ip
    except Exception:
        return "127.0.0.1"
