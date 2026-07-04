# CPU 采样跨 worker 指令总线（对齐 NestJS MonDiagProfileBusService）
# 在 lifespan 启动时订阅 qadmin:diag:profile:cmd，收到指令(targets 含本 WORKER_ID)就本地采样并把结果写 result key
# 发起方(cpu-profile 带 worker 参数)发布指令后轮询 result key 取回；不带 worker 则直接采本进程
# 与 config:refresh 不同(那是单向广播无回包)，这里是请求-应答(result key + 轮询)，故独立 duplicate 连接订阅
import asyncio
import json
import secrets

from app.core.redis_keys import DiagProfileKeyTTL, DiagProfileKeys
from app.infra.redis import redis
from app.infra.worker import WORKER_ID
from app.log import get_logger
from app.modules.monitor import mon_diagnostics_service
from app.modules.monitor import mon_worker_service

logger = get_logger("diagnostics")

# 支持 CPU 采样的语言（py 用 cProfile / nestjs 用 V8 inspector / go pprof / rust）；其余 worker 返回"暂不支持"
_PROFILEABLE_LANGS = {"python", "nestjs", "go", "rust"}

# 订阅器句柄（lifespan 启停）
_pubsub = None
_listen_task: asyncio.Task | None = None


# 本地安全采样：异常不抛出，包成错误结构返回（写回 result 供发起方感知）
async def _profile_local_safe(seconds: int, top: int, raw: bool) -> dict:
    try:
        return await mon_diagnostics_service.run_cpu_profile(seconds, top, raw)
    except Exception as e:
        logger.exception("CPU 采样失败")
        return {"workerId": WORKER_ID, "lang": "python", "error": str(e) or "采样失败"}


# 处理一条采样指令：仅当 targets 含本 worker 才采样，采完写 result key（TTL 兜底防发起方掉线泄漏）
async def _handle_command(message: str) -> None:
    cmd = json.loads(message)
    targets = cmd.get("targets")
    if not isinstance(targets, list) or WORKER_ID not in targets:
        return
    seconds = min(60, max(1, int(cmd.get("seconds") or 10)))
    top = min(200, max(1, int(cmd.get("top") or 30)))
    result = await _profile_local_safe(seconds, top, bool(cmd.get("raw")))
    try:
        await redis.set(
            DiagProfileKeys.result(cmd["requestId"], WORKER_ID),
            json.dumps(result),
            ex=DiagProfileKeyTTL.RESULT,
        )
    except Exception:
        logger.exception("采样结果写回失败")


# 订阅循环：收到 cmd channel 消息就异步处理（.catch 防 unhandled）
async def _listen() -> None:
    global _pubsub
    async for msg in _pubsub.listen():
        if msg.get("type") != "message":
            continue
        asyncio.create_task(_run_handler(msg["data"]))


# 单条指令处理包装：异常打全堆栈不冒泡到订阅循环
async def _run_handler(data: str) -> None:
    try:
        await _handle_command(data)
    except Exception:
        logger.exception("采样指令处理失败")


# lifespan 启动：duplicate 一条订阅连接订阅 cmd channel
async def start() -> None:
    global _pubsub, _listen_task
    _pubsub = redis.pubsub()
    await _pubsub.subscribe(DiagProfileKeys.cmd_channel)
    _listen_task = asyncio.create_task(_listen())
    logger.info("CPU 采样指令总线已订阅")


# lifespan 关闭：取消监听 + 退订
async def stop() -> None:
    global _pubsub, _listen_task
    if _listen_task:
        _listen_task.cancel()
        _listen_task = None
    if _pubsub:
        try:
            await _pubsub.unsubscribe(DiagProfileKeys.cmd_channel)
            await _pubsub.aclose()
        except Exception:
            logger.exception("退订 CPU 采样指令总线失败")
        _pubsub = None
    logger.info("CPU 采样指令总线已退订")


# 在线 worker 列表（供采样目标选择，复用 mon_worker_service）
async def list_workers() -> list[dict]:
    return await mon_worker_service.get_worker_list()


# 发布采样指令
async def _publish_command(request_id: str, targets: list[str], seconds: int, top: int, raw: bool) -> None:
    await redis.publish(
        DiagProfileKeys.cmd_channel,
        json.dumps({"requestId": request_id, "targets": targets, "seconds": seconds, "top": top, "raw": raw, "wid": WORKER_ID}),
    )


# 轮询取回某 worker 的采样结果（取到即删；超时返回未响应）
async def _await_result(request_id: str, worker_id: str, seconds: int) -> dict:
    key = DiagProfileKeys.result(request_id, worker_id)
    deadline = asyncio.get_event_loop().time() + seconds + 10
    while asyncio.get_event_loop().time() < deadline:
        raw = await redis.get(key)
        if raw:
            await redis.delete(key)
            return json.loads(raw)
        await asyncio.sleep(0.25)
    return {"workerId": worker_id, "error": "worker 未响应（可能离线、繁忙或不支持采样）"}


# 派发采样：无 target 采本进程；target=all 广播全部可采 worker；指定单个则总线点对点
async def dispatch(target: str | None, seconds: int, top: int, raw: bool) -> dict:
    if not target:
        return await mon_diagnostics_service.run_cpu_profile(seconds, top, raw)

    workers = await mon_worker_service.get_worker_list()

    if target == "all":
        profileable = [w for w in workers if w["lang"] in _PROFILEABLE_LANGS]
        request_id = f"{WORKER_ID}_{secrets.token_hex(8)}"
        if profileable:
            await _publish_command(request_id, [w["id"] for w in profileable], seconds, top, raw)
        results = []
        for w in workers:
            if w["lang"] in _PROFILEABLE_LANGS:
                results.append(await _await_result(request_id, w["id"], seconds))
            else:
                results.append({"workerId": w["id"], "lang": w["lang"], "error": f"{w['lang']} 暂不支持采样"})
        return {"results": results}

    target_worker = next((w for w in workers if w["id"] == target), None)
    if not target_worker:
        return {"workerId": target, "error": "worker 不在线"}
    if target_worker["lang"] not in _PROFILEABLE_LANGS:
        return {"workerId": target, "lang": target_worker["lang"], "error": f"{target_worker['lang']} 暂不支持采样"}
    request_id = f"{WORKER_ID}_{secrets.token_hex(8)}"
    await _publish_command(request_id, [target], seconds, top, raw)
    return await _await_result(request_id, target, seconds)
