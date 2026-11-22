# 代理健康检查/质量检测服务（对齐 NestJS ProxyHealthService）
# 用 httpx.AsyncClient 走代理探测目标 URL 测延迟可达；健康历史写 Redis List（<=50 条 7 天 TTL）
# httpx 走 http/https/socks5/socks5h 代理（socks 需 socksio，见 RESULT notes）；
# socks5+tls 为非标准协议 httpx 不支持，探测时按"协议不支持"失败处理（note 注明）
import asyncio
import json

import httpx
from sqlalchemy import select

from app.core.redis_keys import ProxyPoolKeys, ProxyPoolKeyLimits, ProxyPoolKeyTTL
from app.core import tenant_context
from app.infra.redis import redis
from app.libs import utc_now
from app.log import get_logger

from app.biz.proxy_pool import proxy_core

logger = get_logger("proxy_pool")
from app.biz.proxy_pool import proxy_stats_buffer
from app.biz.proxy_pool.proxy_entities import PROXY_STATUS_ENABLED, Proxy, ProxyConfig
from app.biz.proxy_pool.proxy_tenant import scoped, require_owned, config_query, config_owner

_HEALTH_CHECK_URL = "https://www.google.com"
_HEALTH_CHECK_TIMEOUT = 10.0
_CONCURRENCY = 10
_HEALTH_CONFIG_KEY = "health_check"
_DEFAULT_HEALTH_CONFIG = {"cronEnabled": True}
# 健康探测的 CH 请求日志 context_key（对齐 NestJS 健康探测走 'health_check' 上下文）
_HEALTH_CONTEXT_KEY = "health_check"


# 把一次探测结果写进 CH 请求日志 buffer（本端唯一产生请求结果数据的点，ctx='health_check'）
# 纯内存 append，不 await、不抛（buffer 内部已限上限），CH 不可用走 flush 旁路不影响健康主流程
def _record_health_to_ch(tenant_id: int, proxy_id: int, result: dict) -> None:
    healthy = result["healthy"]
    ok = 1 if healthy else 0
    # 失败按状态码优先、再按错误串归类传输层错误（成功时 insert 侧会强制 'ok'）
    if healthy:
        error_type = "ok"
    elif result.get("statusCode") is not None:
        error_type = proxy_core.classify_proxy_error_from_status(result.get("statusCode"))
    elif result.get("error"):
        error_type = proxy_core.classify_proxy_error(Exception(str(result["error"])))
    else:
        error_type = "other"
    proxy_stats_buffer.record_request_log(tenant_id, proxy_id, _HEALTH_CONTEXT_KEY, ok, result.get("latencyMs", 0), error_type)


# httpx 代理参数（socks5+tls 非标准，httpx 不支持，调用方据 None 返回判定不可探测）
# httpx 0.28 用 mounts 区分协议代理；socks 需安装 socksio（httpx[socks]）
def _build_async_client(proxy_url: str) -> httpx.AsyncClient | None:
    normalized = proxy_url.strip()
    scheme = normalized.split("://", 1)[0].lower()
    if scheme == "socks5+tls":
        return None
    # socks5h httpx 不识别 scheme 名，按 socks5 处理（DNS 远端解析行为由 socksio 决定）
    if scheme == "socks5h":
        normalized = "socks5://" + normalized.split("://", 1)[1]
    # 显式 connect 子超时防 socks 握手挂死（对齐 NestJS 快速失败）：connect 5s、总 10s
    timeout = httpx.Timeout(_HEALTH_CHECK_TIMEOUT, connect=5.0)
    return httpx.AsyncClient(proxy=normalized, timeout=timeout, verify=False, follow_redirects=False)


# ========== 健康检查配置 ==========


async def get_config(db) -> dict:
    row = (await db.execute(config_query(ProxyConfig, _HEALTH_CONFIG_KEY))).scalar_one_or_none()
    if row and row.config_json:
        return {**_DEFAULT_HEALTH_CONFIG, **row.config_json}
    return {**_DEFAULT_HEALTH_CONFIG}


async def update_config(db, partial: dict) -> dict:
    current = await get_config(db)
    merged = {**current, **{k: v for k, v in partial.items() if v is not None}}
    now = utc_now()
    row = (await db.execute(config_query(ProxyConfig, _HEALTH_CONFIG_KEY))).scalar_one_or_none()
    if row is not None:
        row.config_json = merged
        row.update_time = now
    else:
        db.add(ProxyConfig(tenant_id=config_owner(), config_key=_HEALTH_CONFIG_KEY, config_value="", description="健康检查配置", config_json=merged, create_time=now, update_time=now))
    await db.flush()
    # 广播配置变更（数据面健康 cron 开关搭车同步）
    from app.biz.proxy_pool import proxy_service

    await proxy_service._publish_config_changed()
    return merged


# ========== 单个/批量健康探测 ==========


# 探测单个代理 URL：HEAD 请求测可达 + 延迟（对齐 checkProxy）
async def _probe(proxy_url: str) -> dict:
    start = utc_now().timestamp()
    client = _build_async_client(proxy_url)
    if client is None:
        return {"healthy": False, "latencyMs": 0, "error": "socks5+tls 协议探测暂不支持（httpx 限制）"}
    try:
        async with client:
            resp = await client.head(_HEALTH_CHECK_URL)
            latency_ms = int((utc_now().timestamp() - start) * 1000)
            healthy = 200 <= resp.status_code < 400
            return {"healthy": healthy, "latencyMs": latency_ms, "statusCode": resp.status_code}
    except Exception as e:
        logger.warning(f"代理探测失败: {e}")
        latency_ms = int((utc_now().timestamp() - start) * 1000)
        return {"healthy": False, "latencyMs": latency_ms, "error": str(e)}


async def check_proxy_by_id(db, proxy_id: int) -> dict:
    row = await require_owned(db, Proxy, proxy_id)
    result = await _probe(row.url)
    result["request"] = {"url": _HEALTH_CHECK_URL, "method": "HEAD", "proxy": proxy_core.mask_proxy_url(row.url)}
    await _on_health_changed(db, row, result["healthy"])
    await record_health_check(proxy_id, result)
    _record_health_to_ch(row.tenant_id, proxy_id, result)
    return result


# 健康状态变更：连续失败 >=3 置不健康；恢复健康即重置（对齐 onHealthChanged 的 DB 部分）
async def _on_health_changed(db, row: Proxy, healthy: bool) -> None:
    now = utc_now()
    if healthy:
        row.is_healthy = 1
        row.health_check_failures = 0
        row.last_health_check = now
        row.update_time = now
    else:
        row.health_check_failures = (row.health_check_failures or 0) + 1
        row.last_health_check = now
        row.update_time = now
        if row.health_check_failures >= 3 and row.is_healthy == 1:
            row.is_healthy = 0
    await db.flush()
    # 同步最新 isHealthy 到 Redis configs，广播数据面重建路由
    from app.biz.proxy_pool import proxy_service

    await proxy_service._sync_proxy_to_redis(db, row.id)
    await proxy_service._publish_config_changed()


# 全量健康检查（带分布式锁，多 worker 互斥）；返回是否抢到锁执行
async def try_manual_check_all(db) -> bool:
    token = f"py:{utc_now().timestamp()}"
    acquired = await redis.set(ProxyPoolKeys.health_check_lock, token, px=120_000, nx=True)
    if not acquired:
        return False
    try:
        await _check_all(db)
        return True
    finally:
        from app.core.redis_keys import RELEASE_LOCK_LUA

        await redis.eval(RELEASE_LOCK_LUA, 1, ProxyPoolKeys.health_check_lock, token)


async def _check_all(db, *, cron: bool = False) -> None:
    rows = (await db.execute(scoped(select(Proxy).where(Proxy.status == PROXY_STATUS_ENABLED), Proxy))).scalars().all()
    if cron:
        configs = (await db.execute(select(ProxyConfig).where(ProxyConfig.config_key == _HEALTH_CONFIG_KEY))).scalars().all()
        disabled = {row.tenant_id for row in configs if (row.config_json or {}).get("cronEnabled") is False}
        rows = [row for row in rows if (row.tenant_id if tenant_context.is_enabled() else 0) not in disabled]
    if not rows:
        return
    sem = asyncio.Semaphore(_CONCURRENCY)

    async def _one(row: Proxy) -> None:
        async with sem:
            result = await _probe(row.url)
            result["request"] = {"url": _HEALTH_CHECK_URL, "method": "HEAD", "proxy": proxy_core.mask_proxy_url(row.url)}
            await _on_health_changed(db, row, result["healthy"])
            _record_health_to_ch(row.tenant_id, row.id, result)
            try:
                await record_health_check(row.id, result)
            except Exception:
                logger.exception("记录健康检查历史失败")

    await asyncio.gather(*[_one(r) for r in rows])


# 批量检查代理 URL（不需先创建，最多 100 个）
async def check_proxy_urls(urls: list[str]) -> list[dict]:
    sem = asyncio.Semaphore(_CONCURRENCY)

    async def _one(url: str) -> dict:
        async with sem:
            result = await _probe(url)
            return {"url": url, **{k: result[k] for k in ("healthy", "latencyMs") if k in result}, **({"error": result["error"]} if result.get("error") else {})}

    return await asyncio.gather(*[_one(u) for u in urls])


# ========== 健康检查历史（Redis List）==========


async def record_health_check(proxy_id: int, result: dict) -> None:
    key = ProxyPoolKeys.health_history(proxy_id)
    entry = json.dumps({
        "time": utc_now().isoformat() + "Z",
        "healthy": result["healthy"],
        "latencyMs": result["latencyMs"],
        "statusCode": result.get("statusCode"),
        "error": result.get("error"),
        "request": result.get("request"),
    })
    pipe = redis.pipeline()
    pipe.lpush(key, entry)
    pipe.ltrim(key, 0, ProxyPoolKeyLimits.HEALTH_HISTORY_MAX - 1)
    pipe.expire(key, ProxyPoolKeyTTL.HEALTH_HISTORY)
    await pipe.execute()


async def get_health_history(db, proxy_id: int) -> list[dict]:
    await require_owned(db, Proxy, proxy_id)
    raw = await redis.lrange(ProxyPoolKeys.health_history(proxy_id), 0, -1)
    out: list[dict] = []
    for item in raw:
        try:
            parsed = json.loads(item)
            if parsed.get("time"):
                out.append(parsed)
        except Exception:
            logger.exception("健康历史反序列化失败")
    return out


async def clear_health_history(db, proxy_id: int) -> None:
    await require_owned(db, Proxy, proxy_id)
    await redis.delete(ProxyPoolKeys.health_history(proxy_id))


# ========== 代理质量检测（基础连通性 + 上游可达性）==========

_QUALITY_TIMEOUT = 8.0


async def check_proxy_quality(db, proxy_id: int) -> dict:
    row = await require_owned(db, Proxy, proxy_id)

    items: list[dict] = []
    exit_ip = ""
    exit_region = ""
    base_latency_ms = 0

    client = _build_async_client(row.url)
    if client is None:
        return {
            "proxyId": proxy_id, "score": 0, "grade": "F",
            "summary": "socks5+tls 协议质量检测暂不支持（httpx 限制）",
            "exitIp": "", "exitRegion": "", "baseLatencyMs": 0,
            "checkedAt": int(utc_now().timestamp() * 1000), "items": [],
        }

    async with client:
        # 1. 基础连通性（获取出口 IP）
        base = await _quality_target("base_connectivity", _base_connectivity(client))
        if base.get("_exitIp"):
            exit_ip = base.pop("_exitIp")
            exit_region = base.pop("_exitRegion", "")
            base_latency_ms = base.get("latencyMs", 0)
        base.pop("_exitIp", None)
        base.pop("_exitRegion", None)
        items.append(base)

        # 2-5. 上游可达性并行
        upstream = await asyncio.gather(
            _quality_target("openai", _judge_upstream(client, "https://api.openai.com/v1/models", "GET", [200, 401])),
            _quality_target("anthropic", _judge_upstream(client, "https://api.anthropic.com/v1/messages", "GET", [401, 405, 400])),
            _quality_target("gemini", _judge_upstream(client, "https://generativelanguage.googleapis.com/$discovery/rest", "GET", [200])),
            _quality_target("codex", _judge_upstream(client, "https://codex.openai.com/v1/responses", "POST", [401])),
        )
        items.extend(upstream)

    score = 100
    for item in items:
        if item["status"] == "warn":
            score -= 10
        elif item["status"] == "fail":
            score -= 22
    score = max(0, score)
    grade = "A" if score >= 90 else "B" if score >= 75 else "C" if score >= 60 else "D" if score >= 40 else "F"
    pass_count = sum(1 for i in items if i["status"] == "pass")
    warn_count = sum(1 for i in items if i["status"] == "warn")
    fail_count = sum(1 for i in items if i["status"] == "fail")
    return {
        "proxyId": proxy_id, "score": score, "grade": grade,
        "summary": f"通过 {pass_count} 项，告警 {warn_count} 项，失败 {fail_count} 项",
        "exitIp": exit_ip, "exitRegion": exit_region, "baseLatencyMs": base_latency_ms,
        "checkedAt": int(utc_now().timestamp() * 1000), "items": items,
    }


# 单项检测包装（捕获异常，保留耗时）
async def _quality_target(target: str, coro) -> dict:
    start = utc_now().timestamp()
    try:
        result = await coro
        return {"target": target, **result}
    except Exception as e:
        logger.warning(f"质量检测项失败 target={target}: {e}")
        return {"target": target, "status": "fail", "latencyMs": int((utc_now().timestamp() - start) * 1000), "message": str(e)[:200]}


async def _base_connectivity(client: httpx.AsyncClient) -> dict:
    start = utc_now().timestamp()
    resp = await client.get("http://ip-api.com/json/?fields=query,country,regionName", timeout=_QUALITY_TIMEOUT)
    latency = int((utc_now().timestamp() - start) * 1000)
    if resp.status_code == 200:
        data = resp.json()
        if data.get("query"):
            region = " / ".join(x for x in (data.get("country"), data.get("regionName")) if x)
            return {"status": "pass", "httpStatus": 200, "latencyMs": latency, "message": f"出口 IP: {data['query']}", "_exitIp": data["query"], "_exitRegion": region}
    return {"status": "fail", "httpStatus": resp.status_code, "latencyMs": latency, "message": f"意外状态码 {resp.status_code}"}


# 返回内部协程（由 _quality_target await），故本函数非 async
def _judge_upstream(client: httpx.AsyncClient, url: str, method: str, allowed: list[int]):
    async def _inner() -> dict:
        start = utc_now().timestamp()
        if method == "POST":
            resp = await client.post(url, content="{}", headers={"content-type": "application/json"}, timeout=_QUALITY_TIMEOUT)
        else:
            resp = await client.get(url, timeout=_QUALITY_TIMEOUT)
        latency = int((utc_now().timestamp() - start) * 1000)
        status = resp.status_code
        if status == 403:
            return {"status": "fail", "httpStatus": status, "latencyMs": latency, "message": "IP 被封禁"}
        if status == 429:
            return {"status": "warn", "httpStatus": status, "latencyMs": latency, "message": "被限流 (429)"}
        if status in allowed:
            ok = 200 <= status < 300
            return {"status": "pass" if ok else "warn", "httpStatus": status, "latencyMs": latency, "message": "正常" if ok else f"可达 ({status})"}
        return {"status": "fail", "httpStatus": status, "latencyMs": latency, "message": f"非预期状态码 {status}"}

    return _inner()
