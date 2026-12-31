# 原生 WebSocket 推送（对齐 NestJS websocket.service.ts），仅在 WEBSOCKET_ENABLE=true 时挂载
# 握手时用 JWT 认证，维护 userId -> 连接集合做定向推送；订阅 app_events 'notify' 事件推送站内信
# 局限：user_sockets 为单实例内存态，多实例定向推送需自行接 Redis 广播（同 NestJS）
import asyncio
import json
import time

from fastapi import APIRouter, WebSocket, WebSocketDisconnect
from jwt import InvalidTokenError

from app.core import app_events, tenant_context
from app.core.security import parse_token
from app.core.response import ApiException
from app.db.session import SessionFactory
from app.log import get_logger
from app.modules.system import auth_service, tenant_service

router = APIRouter()

# userId -> 该用户的所有活跃连接
_user_sockets: dict[int, set[WebSocket]] = {}
_socket_tokens: dict[WebSocket, str] = {}
_socket_locks: dict[WebSocket, asyncio.Lock] = {}
logger = get_logger("websocket")
# ws 推送在事件回调（同步上下文）里发起，需投递到事件循环
_loop: asyncio.AbstractEventLoop | None = None


# 推送给指定用户的所有连接（对齐 sendToUser）
def send_to_user(user_id: int, event: str, data: dict) -> None:
    sockets = _user_sockets.get(user_id)
    if not sockets or _loop is None:
        return
    payload = json.dumps({"event": event, "data": data}, ensure_ascii=False)
    for socket in list(sockets):
        asyncio.run_coroutine_threadsafe(_safe_send(socket, payload), _loop)


# 广播给所有连接（对齐 broadcast）
def broadcast(event: str, data: dict) -> None:
    if _loop is None:
        return
    payload = json.dumps({"event": event, "data": data}, ensure_ascii=False)
    for sockets in list(_user_sockets.values()):
        for socket in list(sockets):
            asyncio.run_coroutine_threadsafe(_safe_send(socket, payload), _loop)


# 当前在线用户数（对齐 onlineUserCount）
def online_user_count() -> int:
    return len(_user_sockets)


async def _safe_send(socket: WebSocket, payload: str) -> None:
    lock = _socket_locks.get(socket)
    if lock is None:
        return
    async with lock:
        token = _socket_tokens.get(socket)
        if token is None:
            return
        try:
            await _authenticate(token)
            await socket.send_text(payload)
        except (ApiException, InvalidTokenError, WebSocketDisconnect):
            logger.debug("WebSocket 会话已失效", exc_info=True)
            _socket_tokens.pop(socket, None)
            try:
                await socket.close(code=1008)
            except Exception:
                logger.debug("关闭失效 WebSocket 时连接已结束", exc_info=True)
        except Exception:
            logger.exception("WebSocket 推送失败")
            _socket_tokens.pop(socket, None)
            try:
                await socket.close(code=1011)
            except Exception:
                logger.debug("关闭 WebSocket 时连接已结束", exc_info=True)


async def _authenticate(token: str) -> dict:
    payload = parse_token(token)
    async with SessionFactory() as db:
        tenant_id, _ = await auth_service.validate_token(db, payload, token)
        if tenant_context.is_enabled():
            await tenant_service.valid_tenant(db, tenant_id)
    return payload


async def _accept_session(websocket: WebSocket, token: str):
    payload = await _authenticate(token)
    await websocket.accept()
    _socket_tokens[websocket] = token
    _socket_locks[websocket] = asyncio.Lock()
    return payload


# token 取自连接 URL 的 query（ws://host/ws?token=xxx）或 sec-websocket-protocol 头（对齐 extractToken）
def _extract_token(websocket: WebSocket) -> str | None:
    token = websocket.query_params.get("token")
    if token:
        return token
    proto = websocket.headers.get("sec-websocket-protocol")
    return proto or None


@router.websocket("/ws")
async def ws_endpoint(websocket: WebSocket):
    token = _extract_token(websocket)
    if not token:
        await websocket.close()
        return
    try:
        payload = await _accept_session(websocket, token)
    except (ApiException, InvalidTokenError):
        logger.debug("WebSocket 握手认证失败", exc_info=True)
        await websocket.close(code=1008)
        return
    except Exception:
        logger.exception("WebSocket 握手校验失败")
        await websocket.close(code=1011)
        return
    user_id = payload["userId"]
    _user_sockets.setdefault(user_id, set()).add(websocket)
    idle = payload.get("idle", 0)
    interval = min(900, max(15, idle // 3)) if idle > 0 else 900
    try:
        while True:
            try:
                async with asyncio.timeout(min(interval, payload["exp"] - time.time())):
                    while True:
                        await websocket.receive_text()
            except TimeoutError:
                await _authenticate(token)
    except (ApiException, InvalidTokenError):
        await websocket.close(code=1008)
    except WebSocketDisconnect:
        pass
    finally:
        _socket_tokens.pop(websocket, None)
        _socket_locks.pop(websocket, None)
        sockets = _user_sockets.get(user_id)
        if sockets:
            sockets.discard(websocket)
            if not sockets:
                _user_sockets.pop(user_id, None)


# 启动：记录事件循环 + 订阅 notify 事件（由 main lifespan 在 WEBSOCKET_ENABLE 时调用）
def start() -> None:
    global _loop
    _loop = asyncio.get_running_loop()
    # 订阅业务事件 -> 推送给目标用户（站内信等）
    app_events.on("notify", lambda data: send_to_user(data["userId"], "notify", {"content": data["content"]}))
