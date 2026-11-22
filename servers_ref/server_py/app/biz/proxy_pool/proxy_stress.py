# 代理压测服务（对齐 NestJS ProxyStressService）
# 任务全局状态存 Redis（任何 worker 可读/SSE）；SSE 用 Redis Pub/Sub 跨 worker 推进度
# 跨 worker stop：发布 stop:{taskId}，运行该任务的 worker 订阅后取消
# 流量用 httpx.AsyncClient 走代理并发打；socks5+tls 协议 httpx 不支持（探测/压测降级，见 RESULT notes）
# socks_diag（握手拆分/IP轮转/DNS泄漏/长连接/复用）为 SOCKS 底层诊断，py 用 httpx 高层客户端
#   只能实现 IP 轮转/复用近似，握手拆分/DNS泄漏/长连接需裸 socket+socks 协议，标注为简化实现
import asyncio
import json
import math
import secrets
import time

import httpx
from app.common.error_code import biz_error
from app.core import tenant_context
from app.core.redis_keys import ProxyStressKeys, ProxyStressKeyLimits, ProxyStressKeyTTL
from app.infra.redis import redis
from app.log import get_logger

from app.biz.proxy_pool import proxy_core
from app.biz.proxy_pool.proxy_entities import Proxy
from app.biz.proxy_pool.proxy_tenant import require_owned

logger = get_logger("proxy_pool")

# 预设压测目标（对齐 NestJS PRESET_TARGETS）
PRESET_TARGETS = [
    {"id": "google", "label": "Google", "url": "https://www.google.com", "method": "HEAD"},
    {"id": "cloudflare", "label": "Cloudflare", "url": "https://1.1.1.1/cdn-cgi/trace", "method": "GET"},
    {"id": "openai", "label": "OpenAI API", "url": "https://api.openai.com/v1/models", "method": "GET"},
    {"id": "anthropic", "label": "Anthropic API", "url": "https://api.anthropic.com/v1/messages", "method": "GET"},
    {"id": "gemini", "label": "Gemini API", "url": "https://generativelanguage.googleapis.com/$discovery/rest", "method": "GET"},
    {"id": "httpbin", "label": "HTTPBin", "url": "https://httpbin.org/get", "method": "GET"},
]

_VALID_MODES = {"count", "duration", "step", "bandwidth", "explore", "socks_diag"}
_VALID_METHODS = {"HEAD", "GET", "POST", "PUT", "DELETE", "OPTIONS"}
_RENEW_INTERVAL = 60.0

# 本 worker 运行中的任务：taskId -> {cancel: asyncio.Event, renew: Task, shutdown: bool}
_local_tasks: dict[str, dict] = {}
_stop_sub_task: asyncio.Task | None = None


def get_preset_targets() -> list[dict]:
    return PRESET_TARGETS


# ========== 工具 ==========


def _round2(n: float) -> float:
    return round(n * 100) / 100


def _percentile_index(n: int, p: int) -> int:
    idx = (n * p) // 100 - 1
    return 0 if idx < 0 else (n - 1 if idx >= n else idx)


def _latency_stats(latencies: list[float]) -> dict:
    if not latencies:
        return {"min": 0, "avg": 0, "p50": 0, "p95": 0, "p99": 0, "max": 0, "stdDev": 0}
    s = sorted(latencies)
    n = len(s)
    avg = round(sum(s) / n)
    variance = sum((v - avg) ** 2 for v in s) / n
    return {
        "min": s[0], "avg": avg,
        "p50": s[_percentile_index(n, 50)], "p95": s[_percentile_index(n, 95)],
        "p99": s[_percentile_index(n, 99)], "max": s[n - 1], "stdDev": math.sqrt(variance),
    }


def _classify_error(err: BaseException) -> str:
    return proxy_core.classify_proxy_error(err)


# 延迟收集器
class _Collector:
    def __init__(self):
        self.latencies: list[float] = []
        self.success = 0
        self.fail = 0
        self.errors: dict[str, int] = {}

    def record_success(self, ms: float):
        self.latencies.append(ms)
        self.success += 1

    def record_error(self, err_type: str, ms: float):
        if ms > 0:
            self.latencies.append(ms)
        self.fail += 1
        self.errors[err_type] = self.errors.get(err_type, 0) + 1

    def merge(self, other: "_Collector"):
        self.latencies.extend(other.latencies)
        self.success += other.success
        self.fail += other.fail
        for k, v in other.errors.items():
            self.errors[k] = self.errors.get(k, 0) + v

    def snapshot(self, start: float, total: int, concurrency: int) -> dict:
        completed = self.success + self.fail
        elapsed = time.monotonic() - start
        rps = completed / elapsed if elapsed > 0 else 0
        error_rate = (self.fail / completed * 100) if completed > 0 else 0
        avg = p95 = 0
        if self.latencies:
            s = sorted(self.latencies)
            avg = round(sum(s) / len(s))
            p95 = s[_percentile_index(len(s), 95)]
        return {
            "type": "progress", "completed": completed, "total": total,
            "rps": _round2(rps), "errorRate": _round2(error_rate),
            "latencyAvg": avg, "latencyP95": p95, "concurrency": concurrency,
            "elapsedMs": int((time.monotonic() - start) * 1000),
        }

    def build_result(self, elapsed_ms: int, concurrency: int) -> dict:
        total = self.success + self.fail
        error_rate = (self.fail / total * 100) if total > 0 else 0
        stats = _latency_stats(self.latencies)
        rps = (total / elapsed_ms) * 1000 if elapsed_ms > 0 else 0
        return {
            "proxyId": 0, "proxyName": "", "proxyUrl": "", "targetUrl": "", "mode": "",
            "durationMs": elapsed_ms, "concurrency": concurrency,
            "totalRequests": total, "successCount": self.success, "failCount": self.fail,
            "errorRate": _round2(error_rate),
            "latencyMin": stats["min"], "latencyAvg": stats["avg"], "latencyP50": stats["p50"],
            "latencyP95": stats["p95"], "latencyP99": stats["p99"], "latencyMax": stats["max"],
            "latencyStdDev": _round2(stats["stdDev"]), "rps": _round2(rps),
            "errorBreakdown": dict(self.errors),
        }

    def build_step_result(self, elapsed_ms: int, concurrency: int) -> dict:
        r = self.build_result(elapsed_ms, concurrency)
        return {k: r[k] for k in ("concurrency", "durationMs", "totalRequests", "successCount", "failCount", "errorRate", "latencyAvg", "latencyP50", "latencyP95", "latencyP99", "latencyMax", "latencyStdDev", "rps", "errorBreakdown")}


# httpx 客户端（socks5+tls 不支持返回 None）；keep_alive 控制连接复用
def _build_client(proxy_url: str, keep_alive: bool = True) -> httpx.AsyncClient | None:
    normalized = proxy_url.strip()
    scheme = normalized.split("://", 1)[0].lower()
    if scheme == "socks5+tls":
        return None
    if scheme == "socks5h":
        normalized = "socks5://" + normalized.split("://", 1)[1]
    limits = httpx.Limits(max_keepalive_connections=0 if not keep_alive else 100, max_connections=1000)
    return httpx.AsyncClient(proxy=normalized, timeout=30.0, verify=False, limits=limits, follow_redirects=False)


async def _do_request(client: httpx.AsyncClient, method: str, url: str, timeout: float, collector: _Collector, cancel: asyncio.Event) -> None:
    start = time.monotonic()
    try:
        resp = await client.request(method, url, timeout=timeout)
        await resp.aread()
        latency = (time.monotonic() - start) * 1000
        if 200 <= resp.status_code < 400:
            collector.record_success(latency)
        else:
            collector.record_error(f"http_{resp.status_code}", latency)
    except Exception as e:
        if cancel.is_set():
            return
        collector.record_error(_classify_error(e), (time.monotonic() - start) * 1000)


# 并发跑 count 次
async def _run_concurrent(count: int, concurrency: int, fn, cancel: asyncio.Event) -> None:
    counter = {"n": 0}

    async def worker():
        while counter["n"] < count and not cancel.is_set():
            counter["n"] += 1
            await fn()

    await asyncio.gather(*[worker() for _ in range(min(concurrency, count))])


# 并发跑 duration_ms 时长
async def _run_for_duration(duration_ms: float, concurrency: int, fn, cancel: asyncio.Event) -> None:
    deadline = time.monotonic() + duration_ms / 1000

    async def worker():
        while time.monotonic() < deadline and not cancel.is_set():
            await fn()

    await asyncio.gather(*[worker() for _ in range(concurrency)])


# 定时推进度的后台任务
async def _progress_ticker(collector: _Collector, start: float, total: int, concurrency: int, on_progress, cancel: asyncio.Event):
    try:
        while not cancel.is_set():
            await asyncio.sleep(1)
            if not cancel.is_set():
                on_progress(collector.snapshot(start, total, concurrency))
    except asyncio.CancelledError:
        pass


# ========== 输入校验与上限 ==========

_LIMITS = {"concurrency": 500, "totalCount": 100_000, "durationSec": 300, "timeoutSec": 60, "stepSeconds": 60, "bandwidthSamples": 20, "socksSamples": 20, "keepAliveSec": 120, "stepsLength": 10, "stepMax": 1000}


def _clamp(val, lo, default, hi):
    try:
        n = float(val)
        if not math.isfinite(n):
            n = default
    except (TypeError, ValueError):
        n = default
    return int(min(max(n, lo), hi))


def _validate_and_clamp(req: dict) -> None:
    req["targetUrl"] = req.get("targetUrl") or "https://www.google.com"
    method = (req.get("method") or "").upper()
    req["method"] = method if method in _VALID_METHODS else "HEAD"
    mode = req.get("mode") or ""
    if mode not in _VALID_MODES:
        raise ValueError(f"无效的压测模式: {mode or '(空)'}，可选: {', '.join(_VALID_MODES)}")
    req["mode"] = mode
    req["concurrency"] = _clamp(req.get("concurrency"), 1, 10, _LIMITS["concurrency"])
    req["totalCount"] = _clamp(req.get("totalCount"), 1, 100, _LIMITS["totalCount"])
    req["durationSec"] = _clamp(req.get("durationSec"), 1, 10, _LIMITS["durationSec"])
    req["timeoutSec"] = _clamp(req.get("timeoutSec"), 1, 15, _LIMITS["timeoutSec"])
    if mode == "step":
        steps = req.get("steps") or [10, 50, 100, 200]
        req["steps"] = [_clamp(s, 1, 10, _LIMITS["stepMax"]) for s in steps[:_LIMITS["stepsLength"]]]
        req["stepSeconds"] = _clamp(req.get("stepSeconds"), 5, 10, _LIMITS["stepSeconds"])
    if mode == "bandwidth":
        req["bandwidthUrl"] = req.get("bandwidthUrl") or "https://speed.cloudflare.com/__down?bytes=10000000"
        req["bandwidthSamples"] = _clamp(req.get("bandwidthSamples"), 1, 3, _LIMITS["bandwidthSamples"])
    if mode == "explore":
        req["errorThreshold"] = _clamp(req.get("errorThreshold"), 1, 15, 100)
        req["latencyThreshold"] = _clamp(req.get("latencyThreshold"), 100, 5000, 30000)
        req["stepSeconds"] = _clamp(req.get("stepSeconds"), 5, 10, _LIMITS["stepSeconds"])
    if mode == "socks_diag":
        req["socksSamples"] = _clamp(req.get("socksSamples"), 1, 5, _LIMITS["socksSamples"])
        req["keepAliveSec"] = _clamp(req.get("keepAliveSec"), 5, 30, _LIMITS["keepAliveSec"])


# ========== 任务管理 ==========


async def start_task(db, req: dict) -> dict:
    if not req.get("proxyId") or req["proxyId"] <= 0:
        raise ValueError("proxyId 必填")
    _validate_and_clamp(req)
    proxy = await require_owned(db, Proxy, req["proxyId"])
    tenant_id = tenant_context.get_required_tenant_id()
    index_key = ProxyStressKeys.tenant_tasks(tenant_id)

    # Redis 原子检查并发限制
    active = await redis.incr(ProxyStressKeys.active_count)
    if active > ProxyStressKeyLimits.MAX_CONCURRENT_TASKS:
        await redis.decr(ProxyStressKeys.active_count)
        raise RuntimeError(f"最多同时运行 {ProxyStressKeyLimits.MAX_CONCURRENT_TASKS} 个压测任务")
    await redis.expire(ProxyStressKeys.active_count, ProxyStressKeyTTL.ACTIVE_COUNT)

    task_id = secrets.token_hex(16)
    ticket = secrets.token_hex(16)
    cancel = asyncio.Event()

    pipe = redis.pipeline()
    pipe.hset(ProxyStressKeys.task(task_id), mapping={"status": "running", "ticket": ticket, "tenantId": str(tenant_id), "createdAt": str(int(time.time() * 1000)), "proxyId": str(req["proxyId"]), "mode": req["mode"]})
    pipe.expire(ProxyStressKeys.task(task_id), ProxyStressKeyTTL.TASK)
    pipe.sadd(index_key, task_id)
    pipe.expire(index_key, ProxyStressKeyTTL.TASK)
    await pipe.execute()

    renew = asyncio.create_task(_renew_loop(task_id, index_key))
    _local_tasks[task_id] = {"cancel": cancel, "renew": renew, "shutdown": False}
    _ensure_stop_subscriber()

    # proxy 在请求会话内，拷贝需要的字段供后台任务用（会话关闭后不可访问 ORM 对象）
    proxy_snapshot = {"id": proxy.id, "name": proxy.name, "url": proxy.url}
    asyncio.create_task(_run_and_finalize(task_id, ticket, req, proxy_snapshot, cancel, index_key))
    return {"taskId": task_id, "ticket": ticket}


async def _renew_loop(task_id: str, index_key: str) -> None:
    try:
        while True:
            await asyncio.sleep(_RENEW_INTERVAL)
            await redis.expire(ProxyStressKeys.task(task_id), ProxyStressKeyTTL.TASK)
            await redis.expire(index_key, ProxyStressKeyTTL.TASK)
            await redis.expire(ProxyStressKeys.active_count, ProxyStressKeyTTL.ACTIVE_COUNT)
    except asyncio.CancelledError:
        pass


async def _run_and_finalize(task_id: str, ticket: str, req: dict, proxy: dict, cancel: asyncio.Event, index_key: str) -> None:
    def on_progress(snap: dict) -> None:
        asyncio.create_task(_safe_publish(ProxyStressKeys.progress_channel(task_id), json.dumps(snap)))

    try:
        result = await _run_stress_test(req, proxy, cancel, on_progress)
        if _local_tasks.get(task_id, {}).get("shutdown"):
            _cleanup_local(task_id)
            return
        status = "stopped" if cancel.is_set() else "done"
        await redis.hset(ProxyStressKeys.task(task_id), mapping={"status": status, "result": json.dumps(result)})
        await redis.expire(ProxyStressKeys.task(task_id), ProxyStressKeyTTL.TASK)
        await _safe_publish(ProxyStressKeys.progress_channel(task_id), json.dumps({"type": status, "data": result}))
    except Exception as e:
        logger.exception(f"压测任务执行失败 taskId={task_id}")
        if _local_tasks.get(task_id, {}).get("shutdown"):
            _cleanup_local(task_id)
            return
        await redis.hset(ProxyStressKeys.task(task_id), mapping={"status": "error", "error": str(e)})
        await redis.expire(ProxyStressKeys.task(task_id), ProxyStressKeyTTL.TASK)
        await _safe_publish(ProxyStressKeys.progress_channel(task_id), json.dumps({"type": "error", "data": {"error": str(e)}}))
    finally:
        _cleanup_local(task_id)
        await redis.srem(index_key, task_id)
        await redis.decr(ProxyStressKeys.active_count)


def _cleanup_local(task_id: str) -> None:
    task = _local_tasks.pop(task_id, None)
    if task and task.get("renew"):
        task["renew"].cancel()


async def _safe_publish(channel: str, message: str) -> None:
    try:
        await redis.publish(channel, message)
    except Exception:
        logger.exception("压测进度广播失败")


async def stop_task(task_id: str) -> str | None:
    task = await redis.hgetall(ProxyStressKeys.task(task_id))
    if not task or int(task.get("tenantId") or 0) != tenant_context.get_required_tenant_id():
        raise biz_error("NOT_FOUND")
    local = _local_tasks.get(task_id)
    if local:
        local["cancel"].set()
        return None
    status = task.get("status")
    if not status or status != "running":
        return None  # 幂等：已不在跑视为成功
    await redis.publish(ProxyStressKeys.stop_channel(task_id), "stop")
    return None


async def list_tasks() -> list[dict]:
    tenant_id = tenant_context.get_required_tenant_id()
    index_key = ProxyStressKeys.tenant_tasks(tenant_id)
    task_ids = list(await redis.smembers(index_key))
    pipe = redis.pipeline(transaction=False)
    for task_id in task_ids:
        pipe.hgetall(ProxyStressKeys.task(task_id))
    rows = await pipe.execute() if task_ids else []
    tasks: list[dict] = []
    stale: list[str] = []
    for task_id, data in zip(task_ids, rows):
        if data.get("status") != "running" or int(data.get("tenantId") or 0) != tenant_id:
            stale.append(task_id)
            continue
        tasks.append({
            "taskId": task_id,
            "status": data["status"],
            "createdAt": int(data.get("createdAt") or 0),
            "proxyId": int(data.get("proxyId") or 0),
            "mode": data.get("mode") or "",
        })
    if stale:
        await redis.srem(index_key, *stale)
    tasks.sort(key=lambda t: t["createdAt"], reverse=True)
    return tasks


# 跨 worker stop 信号订阅（任何 worker 发 stop:{taskId}，运行该任务的 worker 取消）
def _ensure_stop_subscriber() -> None:
    global _stop_sub_task
    if _stop_sub_task is None or _stop_sub_task.done():
        _stop_sub_task = asyncio.create_task(_stop_subscribe_loop())


async def _stop_subscribe_loop() -> None:
    try:
        pubsub = redis.pubsub()
        await pubsub.psubscribe(ProxyStressKeys.stop_channel("*"))
        async for msg in pubsub.listen():
            if msg.get("type") != "pmessage":
                continue
            channel = msg["channel"]
            task_id = channel.split(":")[-1]
            local = _local_tasks.get(task_id)
            if local:
                local["cancel"].set()
    except asyncio.CancelledError:
        pass
    except Exception:
        logger.exception("stop 订阅异常")


# ========== SSE 流式推送（任何 worker 都能 serve）==========

_TERMINAL = ("done", "error", "stopped")


# 异步生成器：产出 SSE data 行（StreamingResponse 消费）；ticket 鉴权
async def stream_sse(task_id: str, ticket: str):
    task_data = await redis.hgetall(ProxyStressKeys.task(task_id))
    if not task_data.get("status"):
        yield _sse({"type": "error", "data": {"error": "任务不存在"}})
        return
    if not ticket or ticket != task_data.get("ticket"):
        yield _sse({"type": "error", "data": {"error": "ticket 无效"}})
        return

    yield _sse({"type": "connected", "data": {"taskId": task_id, "status": task_data["status"]}})

    # 初次读取已是终态
    if task_data["status"] in _TERMINAL:
        if task_data.get("result"):
            yield _sse({"type": task_data["status"], "data": json.loads(task_data["result"])})
        elif task_data.get("error"):
            yield _sse({"type": task_data["status"], "data": {"error": task_data["error"]}})
        return

    pubsub = redis.pubsub()
    channel = ProxyStressKeys.progress_channel(task_id)
    await pubsub.subscribe(channel)
    try:
        # 订阅后回读一次终态，补发订阅窗口间完成的任务
        recheck = await redis.hgetall(ProxyStressKeys.task(task_id))
        if recheck.get("status") in _TERMINAL:
            if recheck.get("result"):
                yield _sse({"type": recheck["status"], "data": json.loads(recheck["result"])})
            elif recheck.get("error"):
                yield _sse({"type": recheck["status"], "data": {"error": recheck["error"]}})
            return
        async for msg in pubsub.listen():
            if msg.get("type") != "message":
                continue
            try:
                snap = json.loads(msg["data"])
            except Exception:
                continue
            yield _sse(snap)
            if snap.get("type") in _TERMINAL:
                return
    finally:
        await pubsub.unsubscribe(channel)
        await pubsub.aclose()


def _sse(obj: dict) -> str:
    return f"data: {json.dumps(obj)}\n\n"


# ========== 核心压测逻辑 ==========


async def _run_stress_test(req: dict, proxy: dict, cancel: asyncio.Event, on_progress) -> dict:
    client = _build_client(proxy["url"])
    if client is None and req["mode"] != "socks_diag":
        raise RuntimeError("socks5+tls 协议压测暂不支持（httpx 限制）")

    mode = req["mode"]
    if mode == "step":
        result = await _run_step(client, req, cancel, on_progress)
    elif mode == "duration":
        result = await _run_duration(client, req, cancel, on_progress)
    elif mode == "bandwidth":
        result = await _run_bandwidth(client, req, cancel, on_progress)
    elif mode == "explore":
        result = await _run_explore(client, req, cancel, on_progress)
    elif mode == "socks_diag":
        result = await _run_socks_diag(proxy, req, cancel, on_progress)
    else:
        result = await _run_count(client, req, cancel, on_progress)

    if client is not None:
        await client.aclose()
    result["proxyId"] = proxy["id"]
    result["proxyName"] = proxy["name"]
    result["proxyUrl"] = proxy_core.mask_proxy_url(proxy["url"])
    result["targetUrl"] = req["targetUrl"]
    result["mode"] = mode
    return result


async def _run_count(client, req, cancel, on_progress) -> dict:
    collector = _Collector()
    start = time.monotonic()
    ticker = asyncio.create_task(_progress_ticker(collector, start, req["totalCount"], req["concurrency"], on_progress, cancel))
    await _run_concurrent(req["totalCount"], req["concurrency"], lambda: _do_request(client, req["method"], req["targetUrl"], req["timeoutSec"], collector, cancel), cancel)
    ticker.cancel()
    return collector.build_result(int((time.monotonic() - start) * 1000), req["concurrency"])


async def _run_duration(client, req, cancel, on_progress) -> dict:
    collector = _Collector()
    start = time.monotonic()
    ticker = asyncio.create_task(_progress_ticker(collector, start, 0, req["concurrency"], on_progress, cancel))
    await _run_for_duration(req["durationSec"] * 1000, req["concurrency"], lambda: _do_request(client, req["method"], req["targetUrl"], req["timeoutSec"], collector, cancel), cancel)
    ticker.cancel()
    return collector.build_result(int((time.monotonic() - start) * 1000), req["concurrency"])


async def _run_step(client, req, cancel, on_progress) -> dict:
    all_collector = _Collector()
    total_start = time.monotonic()
    step_results: list[dict] = []
    for concurrency in req["steps"]:
        if concurrency < 1 or cancel.is_set():
            continue
        step_collector = _Collector()
        step_start = time.monotonic()
        ticker = asyncio.create_task(_progress_ticker(step_collector, step_start, 0, concurrency, on_progress, cancel))
        await _run_for_duration(req["stepSeconds"] * 1000, concurrency, lambda: _do_request(client, req["method"], req["targetUrl"], req["timeoutSec"], step_collector, cancel), cancel)
        ticker.cancel()
        step_res = step_collector.build_step_result(int((time.monotonic() - step_start) * 1000), concurrency)
        step_results.append(step_res)
        all_collector.merge(step_collector)
        on_progress({"type": "step_complete", "data": step_res})
    final_concurrency = step_results[-1]["concurrency"] if step_results else 0
    result = all_collector.build_result(int((time.monotonic() - total_start) * 1000), final_concurrency)
    result["steps"] = step_results
    return result


async def _run_explore(client, req, cancel, on_progress) -> dict:
    all_collector = _Collector()
    total_start = time.monotonic()
    step_results: list[dict] = []
    max_concurrency = 0
    deadline = time.monotonic() + req["durationSec"]
    concurrency = 5
    while not cancel.is_set() and time.monotonic() < deadline:
        step_collector = _Collector()
        step_start = time.monotonic()
        remain_ms = min(req["stepSeconds"] * 1000, (deadline - time.monotonic()) * 1000)
        if remain_ms <= 0:
            break
        ticker = asyncio.create_task(_progress_ticker(step_collector, step_start, 0, concurrency, on_progress, cancel))
        await _run_for_duration(remain_ms, concurrency, lambda: _do_request(client, req["method"], req["targetUrl"], req["timeoutSec"], step_collector, cancel), cancel)
        ticker.cancel()
        step_res = step_collector.build_step_result(int((time.monotonic() - step_start) * 1000), concurrency)
        step_results.append(step_res)
        all_collector.merge(step_collector)
        on_progress({"type": "step_complete", "data": step_res})
        if step_res["errorRate"] > req["errorThreshold"] or step_res["latencyP95"] > req["latencyThreshold"]:
            break
        max_concurrency = concurrency
        concurrency *= 2
    final_concurrency = max_concurrency or (step_results[0]["concurrency"] if step_results else 0)
    result = all_collector.build_result(int((time.monotonic() - total_start) * 1000), final_concurrency)
    result["steps"] = step_results
    result["maxConcurrency"] = max_concurrency
    return result


async def _run_bandwidth(client, req, cancel, on_progress) -> dict:
    timeout = max(req["timeoutSec"], 60)
    collector = _Collector()
    speeds: list[float] = []
    total_bytes = 0
    total_time_ms = 0
    start = time.monotonic()
    for i in range(req["bandwidthSamples"]):
        if cancel.is_set():
            break
        dl_start = time.monotonic()
        try:
            byte_count = 0
            async with client.stream("GET", req["bandwidthUrl"], timeout=timeout) as resp:
                async for chunk in resp.aiter_bytes():
                    byte_count += len(chunk)
                    if cancel.is_set():
                        break
            time_ms = (time.monotonic() - dl_start) * 1000
            collector.record_success(time_ms)
            total_bytes += byte_count
            total_time_ms += time_ms
            if time_ms > 0:
                speeds.append((byte_count * 8) / (time_ms / 1000) / 1_000_000)
        except Exception as e:
            if cancel.is_set():
                break
            collector.record_error(_classify_error(e), (time.monotonic() - dl_start) * 1000)
        on_progress({"type": "progress", "completed": i + 1, "total": req["bandwidthSamples"], "elapsedMs": int((time.monotonic() - start) * 1000)})
    result = collector.build_result(int((time.monotonic() - start) * 1000), 1)
    if speeds:
        avg = sum(speeds) / len(speeds)
        variance = sum((s - avg) ** 2 for s in speeds) / len(speeds)
        result["bandwidth"] = {
            "downloadBytes": total_bytes, "downloadTimeMs": int(total_time_ms),
            "speedBytesPerSec": round((total_bytes * 1000) / total_time_ms) if total_time_ms > 0 else 0,
            "speedMbps": _round2(avg), "samples": len(speeds),
            "speedMinMbps": _round2(min(speeds)), "speedMaxMbps": _round2(max(speeds)),
            "speedAvgMbps": _round2(avg), "speedStdDevMbps": _round2(math.sqrt(variance)),
        }
    return result


# SOCKS 诊断（简化实现）：py 用 httpx 高层客户端，IP 轮转/复用可近似测量，
# 握手延迟拆分/DNS 泄漏/长连接稳定性需裸 socket + 手写 SOCKS5 协议，本端标注为简化未实现
async def _run_socks_diag(proxy: dict, req: dict, cancel: asyncio.Event, on_progress) -> dict:
    scheme = proxy["url"].split("://", 1)[0].lower()
    if scheme not in ("socks5", "socks5h", "socks5+tls"):
        raise RuntimeError(f"SOCKS 诊断仅支持 SOCKS5/SOCKS5h/SOCKS5+TLS 代理，当前协议: {scheme}")

    result = {
        "proxyId": 0, "proxyName": "", "proxyUrl": "", "targetUrl": "", "mode": "socks_diag",
        "durationMs": 0, "concurrency": 0, "totalRequests": 0, "successCount": 0, "failCount": 0,
        "errorRate": 0, "latencyMin": 0, "latencyAvg": 0, "latencyP50": 0, "latencyP95": 0,
        "latencyP99": 0, "latencyMax": 0, "latencyStdDev": 0, "rps": 0, "errorBreakdown": {},
        "socksDiag": {"handshakeBreakdown": None, "ipRotation": None, "dnsLeak": None, "keepAlive": None, "reuseTest": None},
    }
    start = time.monotonic()
    step = {"n": 0}

    def report(phase: str) -> None:
        step["n"] += 1
        on_progress({"type": "progress", "completed": step["n"], "total": 5, "elapsedMs": int((time.monotonic() - start) * 1000), "data": {"phase": phase}})

    client = _build_client(proxy["url"]) if scheme != "socks5+tls" else None

    report("握手延迟拆分")
    # 握手拆分需裸 socket + SOCKS5 协议，httpx 高层客户端不暴露分阶段耗时，标注简化未实现
    report("IP 轮转检测")
    if not cancel.is_set() and client is not None:
        result["socksDiag"]["ipRotation"] = await _measure_ip_rotation(client, req, cancel)
    report("DNS 泄漏检测")
    # DNS 泄漏需对比裸 SOCKS CONNECT IP vs 域名，需手写 SOCKS 协议，标注简化未实现
    result["socksDiag"]["dnsLeak"] = {"proxyScheme": scheme, "tunnelReachable": None, "proxyDnsWorks": None, "localResolverIp": "", "explanation": "DNS 泄漏诊断需裸 SOCKS5 协议探测，Python 管理端未实现（httpx 限制）"}
    report("长连接稳定性")
    # 长连接需持久 TLS-over-SOCKS socket，httpx 不暴露，标注简化未实现
    report("连接复用测试")
    if not cancel.is_set() and client is not None:
        result["socksDiag"]["reuseTest"] = await _measure_reuse(proxy["url"], req, cancel)

    if client is not None:
        await client.aclose()
    result["durationMs"] = int((time.monotonic() - start) * 1000)
    return result


async def _measure_ip_rotation(client: httpx.AsyncClient, req: dict, cancel: asyncio.Event) -> dict:
    ip_dist: dict[str, int] = {}
    samples = 0
    for _ in range(req["socksSamples"] * 2):
        if cancel.is_set():
            break
        try:
            resp = await client.get("http://ip-api.com/json/?fields=query", timeout=10)
            data = resp.json()
            if data.get("query"):
                ip_dist[data["query"]] = ip_dist.get(data["query"], 0) + 1
                samples += 1
        except Exception:
            logger.exception("IP 轮转检测请求失败")
        await asyncio.sleep(0.2)
    unique = list(ip_dist.keys())
    return {"uniqueIps": unique, "ipCount": len(unique), "ipDist": ip_dist, "samples": samples}


async def _measure_reuse(proxy_url: str, req: dict, cancel: asyncio.Event) -> dict:
    samples = req["socksSamples"]
    timeout = req["timeoutSec"]
    # 新建连接（每次新 client，禁用 keep-alive）
    new_total = 0.0
    new_samples = 0
    for _ in range(samples):
        if cancel.is_set():
            break
        c = _build_client(proxy_url, keep_alive=False)
        if c is None:
            break
        s = time.monotonic()
        try:
            await c.head("https://www.google.com", timeout=timeout)
            new_total += (time.monotonic() - s) * 1000
            new_samples += 1
        except Exception:
            logger.exception("连接复用(新建)失败")
        await c.aclose()
    # 复用连接（同一 client）
    reuse_total = 0.0
    reuse_samples = 0
    reuse_client = _build_client(proxy_url, keep_alive=True)
    if reuse_client is not None:
        for _ in range(samples):
            if cancel.is_set():
                break
            s = time.monotonic()
            try:
                await reuse_client.head("https://www.google.com", timeout=timeout)
                reuse_total += (time.monotonic() - s) * 1000
                reuse_samples += 1
            except Exception:
                logger.exception("连接复用(复用)失败")
        await reuse_client.aclose()
    new_avg = round(new_total / new_samples) if new_samples else 0
    reuse_avg = round(reuse_total / reuse_samples) if reuse_samples else 0
    speedup = _round2(((new_avg - reuse_avg) / new_avg) * 100) if new_avg > 0 and reuse_avg > 0 else 0
    return {"newConnAvgMs": new_avg, "reuseAvgMs": reuse_avg, "speedupPercent": speedup, "samples": samples}


# 优雅停止：取消所有本地任务（lifespan shutdown 调用）
async def shutdown() -> None:
    global _stop_sub_task
    if _stop_sub_task:
        _stop_sub_task.cancel()
    for task_id, task in list(_local_tasks.items()):
        task["shutdown"] = True
        task["cancel"].set()
        if task.get("renew"):
            task["renew"].cancel()
        try:
            await redis.hset(ProxyStressKeys.task(task_id), mapping={"status": "stopped", "error": "服务器正在重启，任务被终止"})
            await redis.expire(ProxyStressKeys.task(task_id), ProxyStressKeyTTL.TASK)
            await redis.publish(ProxyStressKeys.progress_channel(task_id), json.dumps({"type": "stopped", "data": {"error": "服务器正在重启，任务被终止"}}))
            await redis.decr(ProxyStressKeys.active_count)
        except Exception:
            logger.exception("压测任务关停清理失败")
    _local_tasks.clear()
