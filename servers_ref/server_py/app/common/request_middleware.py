# 请求日志中间件：自动记录访问日志/错误日志/操作日志 + 演示环境守卫
# 对齐 NestJS：ApiLogInterceptor(访问/错误日志) + OperationLogInterceptor(操作日志) + DemoEnvironmentGuard
# 审计类写入属非热路径：await 落库，失败打印完整堆栈后忽略，不影响主请求
import json
import re
import time
import traceback

from starlette.middleware.base import BaseHTTPMiddleware
from starlette.responses import JSONResponse, Response

from app.core.config import settings
from app.core.redis_keys import AdminKeys
from app.db.session import SessionFactory
from app.infra.redis import redis
from app.libs import utc_now
from app.log import get_logger
from app.modules.infra.api_log.api_log_entities import ApiAccessLog, ApiErrorLog
from app.modules.monitor.entities import OperLog

logger = get_logger("request_log")


def _client_ip(request) -> str:
    xff = request.headers.get("x-forwarded-for")
    ip = xff.split(",")[0].strip() if xff else (request.client.host if request.client else "")
    return ip.replace("::ffff:", "")


def _location(ip: str) -> str:
    if ip in ("", "127.0.0.1", "localhost", "::1") or ip.startswith(("10.", "192.168.", "172.")):
        return "内网IP"
    return "未知"


def _parse_envelope(body: bytes) -> tuple[int | None, str]:
    try:
        obj = json.loads(body)
        if isinstance(obj, dict):
            return obj.get("code"), obj.get("msg", "")
    except Exception:
        pass
    return None, ""


# 不记访问日志的路径（健康检查/静态/文档/预检）
def _skip_access(request) -> bool:
    if request.method == "OPTIONS":
        return True
    path = request.url.path
    # 文档路径已前缀化到 /api-py 下（见 main.py FastAPI docs_url/openapi_url/redoc_url），白名单同步用前缀匹配
    prefix = settings.api_global_prefix
    return path == "/" or path.startswith(("/upload", f"{prefix}/swagger-ui", f"{prefix}/openapi", f"{prefix}/redoc"))


async def _run(coro) -> None:
    # 非关键审计写入：await 但失败只打印堆栈，不影响主流程
    try:
        await coro
    except Exception:
        logger.exception("审计写入失败")


class RequestLogMiddleware(BaseHTTPMiddleware):
    async def dispatch(self, request, call_next):
        # 演示环境：拦截非 GET 写操作（放行登录/登出）
        if settings.is_demo_env and request.method != "GET":
            prefix = settings.api_global_prefix
            heartbeat = request.method == "POST" and request.url.path == f"{prefix}/session/heartbeat"
            if not heartbeat and request.url.path not in (f"{prefix}/login", f"{prefix}/logout"):
                return JSONResponse(status_code=200, content={"code": 500, "msg": "演示环境,不允许操作"})

        start = time.monotonic()
        ip = _client_ip(request)
        ua = (request.headers.get("user-agent") or "")[:512]

        try:
            response = await call_next(request)
        except Exception as exc:
            await _run(_record_error_log(request, ip, ua, exc))
            raise

        duration = int((time.monotonic() - start) * 1000)
        user_id = int(getattr(request.state, "user_id", 0) or 0)
        content_type = response.headers.get("content-type", "")

        # 仅 JSON 响应需要解析壳 + 操作日志记 jsonResult；二进制(导出/静态)直接放行
        if not content_type.startswith("application/json"):
            if settings.api_access_log_enable and not _skip_access(request):
                await _run(_record_access_log(request, ip, ua, response.status_code, None, "", duration, user_id))
            return response

        body = b"".join([chunk async for chunk in response.body_iterator])
        code, msg = _parse_envelope(body)

        if settings.api_access_log_enable and not _skip_access(request):
            await _run(_record_access_log(request, ip, ua, response.status_code, code, msg, duration, user_id))

        meta = getattr(request.state, "oper_log", None)
        if meta:
            await _run(_record_oper_log(request, ip, body, code, msg, meta, user_id))

        headers = dict(response.headers)
        headers.pop("content-length", None)
        return Response(content=body, status_code=response.status_code, headers=headers, media_type=response.media_type)


# 日志脱敏 denylist：字段名命中即整值打码（对齐 NestJS log_scrub.ts scrubSensitiveData）
# 防密码/第三方密钥写入操作日志、API 访问/错误日志
_SENSITIVE_FIELD_PATTERN = re.compile(
    r"pass|pwd|secret|token|apikey|accesskey|secretkey|privatekey|salt|credential|authorization", re.IGNORECASE
)
_SCRUB_MASK = "***"


# 递归克隆并打码，命中 denylist 的字段整值替换为掩码（对齐 NestJS scrubSensitiveData）
def _scrub_sensitive(data):
    if isinstance(data, dict):
        return {k: (_SCRUB_MASK if _SENSITIVE_FIELD_PATTERN.search(k) else _scrub_sensitive(v)) for k, v in data.items()}
    if isinstance(data, list):
        return [_scrub_sensitive(item) for item in data]
    return data


# 请求参数 JSON（缓存 body 由 handler 读过才有，多部分上传无；query/path 始终可取）
# body 是 JSON 时解析后按字段名脱敏再写库，非 JSON 原样保留（对齐 NestJS 写库前 scrubSensitiveData）
def _request_params(request) -> str:
    cached = getattr(request, "_body", b"") or b""
    body_str = cached.decode("utf-8", "ignore") if cached else ""
    body_val = body_str
    if body_str:
        try:
            body_val = _scrub_sensitive(json.loads(body_str))
        except Exception:
            body_val = body_str
    data = {
        "params": _scrub_sensitive(dict(request.path_params)),
        "query": _scrub_sensitive(dict(request.query_params)),
        "body": body_val,
    }
    return json.dumps(data, ensure_ascii=False)[:2000]


async def _record_access_log(request, ip, ua, status, code, msg, duration, user_id) -> None:
    async with SessionFactory() as session:
        session.add(ApiAccessLog(
            user_id=user_id,
            request_method=request.method,
            request_url=request.url.path[:255],
            request_params=_request_params(request),
            user_ip=ip,
            user_agent=ua,
            status=status,
            result_code=code or 0,
            result_msg=(msg or "")[:512],
            duration=duration,
            create_time=utc_now(),
        ))
        await session.commit()


async def _record_error_log(request, ip, ua, exc) -> None:
    async with SessionFactory() as session:
        session.add(ApiErrorLog(
            user_id=int(getattr(request.state, "user_id", 0) or 0),
            request_method=request.method,
            request_url=request.url.path[:255],
            request_params=_request_params(request),
            user_ip=ip,
            user_agent=ua,
            exception_name=type(exc).__name__[:255],
            exception_message=str(exc),
            exception_stack_trace="".join(traceback.format_exception(type(exc), exc, exc.__traceback__)),
            process_status="0",
            create_time=utc_now(),
        ))
        await session.commit()


async def _record_oper_log(request, ip, body, code, msg, meta, user_id) -> None:
    oper_name = (await redis.get(AdminKeys.name(user_id))) or "" if user_id else ""
    dept_name = (await redis.get(AdminKeys.dept_name(user_id))) or "" if user_id else ""
    endpoint = request.scope.get("endpoint")
    method = f"{endpoint.__module__}.{endpoint.__name__}()" if endpoint else request.url.path
    async with SessionFactory() as session:
        session.add(OperLog(
            title=meta["title"],
            business_type=meta["businessType"],
            method=method[:100],
            request_method=request.method,
            operator_type="1",
            oper_name=oper_name,
            dept_name=dept_name,
            oper_url=request.url.path[:255],
            oper_ip=ip,
            oper_location=_location(ip),
            oper_param=_request_params(request) if meta["saveRequest"] else "",
            json_result=body.decode("utf-8", "ignore")[:2000] if meta["saveResponse"] else "",
            status=0 if code == 200 else 1,
            error_msg=(msg or "")[:2000] if code != 200 else "",
            oper_time=utc_now(),
        ))
        await session.commit()
