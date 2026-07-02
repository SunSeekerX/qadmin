# 原生 WebSocket 推送（对齐 NestJS websocket.service.ts），仅在 WEBSOCKET_ENABLE=true 时挂载
# 握手时用 JWT 认证，维护 userId -> 连接集合做定向推送；订阅 app_events 'notify' 事件推送站内信
# 局限：user_sockets 为单实例内存态，多实例定向推送需自行接 Redis 广播（同 NestJS）
import asyncio
import json

from fastapi import APIRouter, WebSocket, WebSocketDisconnect

from app.core import app_events
from app.core.security import parse_token

router = APIRouter()

# userId -> 该用户的所有活跃连接
_user_sockets: dict[int, set[WebSocket]] = {}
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
    try:
        await socket.send_text(payload)
    except Exception:
        pass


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
        payload = parse_token(token)
        user_id = payload["userId"]
    except Exception:
        await websocket.close()
        return
    await websocket.accept()
    _user_sockets.setdefault(user_id, set()).add(websocket)
    try:
        while True:
            await websocket.receive_text()
    except WebSocketDisconnect:
        pass
    finally:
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
