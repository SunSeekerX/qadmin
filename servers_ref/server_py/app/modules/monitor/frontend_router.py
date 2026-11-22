"""Write-only public collector; reads/configuration require a platform admin session."""

import json

from fastapi import APIRouter, Depends, Request
from fastapi.responses import JSONResponse, Response

from app.common.deps import require_perm, tenant_ignore, throttle
from app.core.response import ApiException, ok_data
from app.log import get_logger

from . import frontend_rules as rules
from .frontend_service import service

router = APIRouter()
log = get_logger("frontend_performance")


def platform_permission(permission):
    permission_dependency = Depends(require_perm(permission))

    async def check(user=permission_dependency):
        if user.get("tenantId") != 0:
            raise ApiException("仅平台管理员可访问前端监控", 403)
        return user

    return check


read = [Depends(tenant_ignore), Depends(platform_permission("monitor:frontend:list"))]
write = [Depends(tenant_ignore), Depends(platform_permission("monitor:frontend:edit"))]


async def bounded_json(request, maximum=65536):
    body = bytearray()
    async for chunk in request.stream():
        body.extend(chunk)
        if len(body) > maximum:
            raise ApiException("请求体超过允许大小", 413)
    try:
        return json.loads(body)
    except (ValueError, UnicodeError):
        raise ApiException("无效JSON", 400)


async def execute(call):
    try:
        return ok_data(await call())
    except PermissionError as e:
        raise ApiException(str(e), 403)
    except (ValueError, TypeError, KeyError, OverflowError) as e:
        raise ApiException(str(e), 400)


@router.post("/monitor/frontend/events", dependencies=[Depends(throttle("frontend-events", 120, 60))])
async def ingest(request: Request):
    async def action():
        return await service.ingest(
            await bounded_json(request), request.headers.get("origin", ""), str(request.base_url).rstrip("/")
        )

    return await execute(action)


@router.get("/monitor/frontend/config", dependencies=read)
async def get_config():
    return await execute(lambda: service.get_config(True))


@router.put("/monitor/frontend/config", dependencies=write)
async def save_config(request: Request):
    async def action():
        return await service.save_config(await bounded_json(request, 262144))

    return await execute(action)


def get_query(request):
    if len(request.query_params.multi_items()) != len(set(request.query_params.keys())):
        raise ValueError("重复查询参数")
    return rules.query(dict(request.query_params))


@router.get("/monitor/frontend/events", dependencies=read)
async def events(request: Request):
    return await execute(lambda: service.events(get_query(request)))


@router.get("/monitor/frontend/summary", dependencies=read)
async def summary(request: Request):
    return await execute(lambda: service.summary(get_query(request)))


@router.get("/monitor/frontend/alerts", dependencies=read)
async def alerts(request: Request):
    return await execute(lambda: service.alert_history(get_query(request)))


class FrontendCollectorMiddleware:
    """Outer ASGI gate bounds wire bytes before other request-body consumers."""

    def __init__(self, app, prefix):
        self.app, self.path = app, prefix.rstrip("/") + "/monitor/frontend/events"

    async def __call__(self, scope, receive, send):
        if scope["type"] != "http" or scope["path"] != self.path or scope["method"] not in ("POST", "OPTIONS"):
            return await self.app(scope, receive, send)
        headers = {k.lower(): v.decode("latin-1") for k, v in scope["headers"]}
        own = scope["scheme"] + "://" + headers.get(b"host", "")
        origin = headers.get(b"origin", "")

        async def fail(status, message):
            await JSONResponse({"code": status, "msg": message}, status_code=status)(scope, receive, send)

        try:
            conf = await service.get_config()
        except Exception:
            log.exception("collector configuration lookup failed")
            return await fail(503, "监控暂不可用")
        if not any(rules.allowed(conf, p["id"], origin, own) for p in conf["projects"]):
            return await fail(403, "来源未开启前端性能采集")
        cors = {
            "Access-Control-Allow-Origin": origin,
            "Vary": "Origin",
            "Access-Control-Allow-Methods": "POST, OPTIONS",
            "Access-Control-Allow-Headers": "Content-Type",
            "Access-Control-Max-Age": "600",
        }
        if scope["method"] == "OPTIONS":
            return await Response(status_code=204, headers=cors)(scope, receive, send)
        if headers.get(b"content-type", "").split(";", 1)[0].strip().lower() != "application/json":
            return await fail(415, "需要application/json")
        body = bytearray()
        while True:
            message = await receive()
            if message["type"] == "http.disconnect":
                return
            body.extend(message.get("body", b""))
            if len(body) > 65536:
                return await fail(413, "上报超过64KiB")
            if not message.get("more_body"):
                break
        delivered = False

        async def replay():
            nonlocal delivered
            if not delivered:
                delivered = True
                return {"type": "http.request", "body": bytes(body), "more_body": False}
            return await receive()

        async def cors_send(message):
            if message["type"] == "http.response.start":
                names = {name.lower().encode() for name in cors}
                message["headers"] = [(k, v) for k, v in message.get("headers", []) if k.lower() not in names] + [
                    (k.encode(), v.encode()) for k, v in cors.items()
                ]
            await send(message)

        await self.app(scope, replay, cors_send)
