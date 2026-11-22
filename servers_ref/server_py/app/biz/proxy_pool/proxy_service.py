# 代理池服务（对齐 NestJS ProxyPoolService 的管理端职责）
# 写路径：MySQL（权威） -> Redis（configs/groups/groupMembers，数据面共享） -> INCR version -> PUBLISH 广播
# py 不承载数据面选路；route-stats / context-stats 读共享 Redis 运行态（数据面 NestJS/Go 写入）做展示
# 程序关联无外键，批量 WHERE IN，时间显式 UTC
import json
from datetime import timezone

from sqlalchemy import delete, func, insert, select

from app.core.redis_keys import ProxyPoolKeys
from app.core import tenant_context
from app.infra.redis import redis
from app.infra.worker import WORKER_ID
from app.libs import parse_time_string, utc_now
from app.log import get_logger

from app.biz.proxy_pool import proxy_core
from app.biz.proxy_pool.proxy_tenant import scoped, require_owned, require_ids, validate_references, config_query, config_owner

logger = get_logger("proxy_pool")
from app.biz.proxy_pool.proxy_entities import (
    Proxy,
    ProxyConfig,
    ProxyGroup,
    ProxyGroupRel,
)

_TRANSPORT_CONFIG_KEY = "transport"


# ========== 行转 dict（字段平铺 camelCase，对齐 NestJS 直接返回实体）==========


def _proxy_to_dict(row: Proxy) -> dict:
    return {
        "id": row.id,
        "tenantId": row.tenant_id,
        "name": row.name,
        "url": row.url,
        "status": row.status,
        "isHealthy": row.is_healthy,
        "lastHealthCheck": row.last_health_check,
        "healthCheckFailures": row.health_check_failures,
        "totalRequests": row.total_requests,
        "successRequests": row.success_requests,
        "avgLatencyMs": row.avg_latency_ms,
        "baseWeight": row.base_weight,
        "tier": row.tier,
        "softConcurrencyLimit": row.soft_concurrency_limit,
        "hardConcurrencyLimit": row.hard_concurrency_limit,
        "lastCapacityProbe": row.last_capacity_probe,
        "transportConfig": row.transport_config,
        "expiresAt": row.expires_at,
        "fallbackMode": row.fallback_mode,
        "backupProxyId": row.backup_proxy_id,
        "expiryWarnDays": row.expiry_warn_days,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


def _group_to_dict(row: ProxyGroup) -> dict:
    return {
        "id": row.id,
        "tenantId": row.tenant_id,
        "name": row.name,
        "description": row.description,
        "status": row.status,
        "sort": row.sort,
        "transportConfig": row.transport_config,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 静态配置（写 Redis configs hash 的形状，数据面读它构建路由）
def _static_config(row: Proxy, group_ids: list[int]) -> dict:
    return {
        "id": row.id,
        "tenantId": row.tenant_id,
        "name": row.name,
        "url": row.url,
        "status": row.status,
        "isHealthy": row.is_healthy == 1,
        "baseWeight": row.base_weight or 30,
        "tier": row.tier or 3,
        "groupIds": group_ids,
        "softConcurrencyLimit": row.soft_concurrency_limit or 0,
        "hardConcurrencyLimit": row.hard_concurrency_limit or 0,
        "transportConfig": row.transport_config or None,
        # DB 存 UTC naive，转 epoch ms 显式按 UTC（供数据面到期判定）
        "expiresAtMs": int(row.expires_at.replace(tzinfo=timezone.utc).timestamp() * 1000) if row.expires_at else None,
        "fallbackMode": row.fallback_mode or "none",
        "backupProxyId": row.backup_proxy_id,
        "expiryWarnDays": row.expiry_warn_days or 0,
    }


def _group_config(row: ProxyGroup) -> dict:
    return {"id": row.id, "tenantId": row.tenant_id, "name": row.name, "status": row.status, "transportConfig": row.transport_config or None}


# ========== Redis 配置广播（数据面 L1 缓存失效用）==========


# 配置变更后 INCR version 再 PUBLISH，使持有 L1 缓存的数据面后端失效重载
async def _publish_config_changed() -> None:
    try:
        version = await redis.incr(ProxyPoolKeys.route_version)
        await redis.publish(ProxyPoolKeys.config_changed_channel, str(version))
    except Exception:
        logger.exception("配置变更广播失败")


# 同步单个代理静态配置到 Redis configs hash
async def _sync_proxy_to_redis(db, proxy_id: int) -> None:
    row = (await db.execute(scoped(select(Proxy).where(Proxy.id == proxy_id), Proxy))).scalar_one_or_none()
    if row is None:
        await redis.hdel(ProxyPoolKeys.configs, str(proxy_id))
        return
    rels = (await db.execute(scoped(select(ProxyGroupRel.group_id).where(ProxyGroupRel.proxy_id == proxy_id), ProxyGroupRel))).scalars().all()
    await redis.hset(ProxyPoolKeys.configs, str(proxy_id), json.dumps(_static_config(row, list(rels))))


# ========== 分页 skip/take（对齐 PaginationPipe）==========


def _skip_take(page_num: int | None, page_size: int | None) -> tuple[int, int]:
    take = page_size if page_size is not None else 0
    skip = (page_num - 1) * page_size if page_num else 0
    return skip, take


# ========== 代理 CRUD ==========


# 到期字段归一化：expiresAt 业务时区字符串转 UTC（空串=清除）；返回写库字段（只含 dto 显式提供的）
def _normalize_expiry(dto: dict) -> dict:
    out: dict = {}
    if "expiresAt" in dto and dto["expiresAt"] is not None:
        out["expires_at"] = parse_time_string(dto["expiresAt"]) if dto["expiresAt"] else None
    if dto.get("fallbackMode") is not None:
        out["fallback_mode"] = dto["fallbackMode"]
    if "backupProxyId" in dto and dto["backupProxyId"] is not None:
        out["backup_proxy_id"] = dto["backupProxyId"]
    if dto.get("expiryWarnDays") is not None:
        out["expiry_warn_days"] = dto["expiryWarnDays"]
    return out


async def create(db, dto: dict) -> dict:
    await validate_references(db, dto)
    now = utc_now()
    tc = proxy_core.sanitize_transport_config(dto.get("transportConfig"))
    row = Proxy(
        tenant_id=tenant_context.get_required_tenant_id(),
        name=dto["name"],
        url=dto["url"],
        remark=dto.get("remark") or "",
        base_weight=dto.get("baseWeight") if dto.get("baseWeight") is not None else 30,
        tier=dto.get("tier") if dto.get("tier") is not None else 3,
        transport_config=tc,
        create_time=now,
        update_time=now,
        **_normalize_expiry(dto),
    )
    db.add(row)
    await db.flush()
    await _sync_proxy_to_redis(db, row.id)
    await _publish_config_changed()
    return {"id": row.id}


async def create_many(db, items: list[dict]) -> dict:
    if not items:
        return {"created": 0, "failed": 0, "createdIds": [], "errors": []}
    valid: list[dict] = []
    errors: list[dict] = []
    for i, item in enumerate(items):
        url = (item.get("url") or "").strip()
        if not url:
            errors.append({"index": i, "url": item.get("url"), "reason": "URL 为空"})
        elif not proxy_core.is_valid_proxy_url(url):
            errors.append({"index": i, "url": url, "reason": "URL 格式错误，需要 protocol://host:port"})
        else:
            valid.append({"name": item.get("name"), "url": url})
    if not valid:
        return {"created": 0, "failed": len(errors), "createdIds": [], "errors": errors}

    now = utc_now()
    created_ids: list[int] = []
    # 批量 INSERT（无 RETURNING，逐行 flush 取自增 id；管理端低频，规模有限）
    for item in valid:
        row = Proxy(tenant_id=tenant_context.get_required_tenant_id(), name=item["name"], url=item["url"], create_time=now, update_time=now)
        db.add(row)
        await db.flush()
        created_ids.append(row.id)
    # 增量写入新代理配置（不清理已有数据，与单个 create 一致）
    for pid in created_ids:
        await _sync_proxy_to_redis(db, pid)
    await _publish_config_changed()
    return {"created": len(created_ids), "failed": len(errors), "createdIds": created_ids, "errors": errors}


async def update(db, proxy_id: int, dto: dict) -> dict:
    row = await require_owned(db, Proxy, proxy_id)
    await validate_references(db, dto)
    if dto.get("name") is not None:
        row.name = dto["name"]
    if dto.get("url") is not None:
        row.url = dto["url"]
    if dto.get("status") is not None:
        row.status = dto["status"]
    if dto.get("remark") is not None:
        row.remark = dto["remark"]
    if dto.get("baseWeight") is not None:
        row.base_weight = dto["baseWeight"]
    if dto.get("tier") is not None:
        row.tier = dto["tier"]
    if "transportConfig" in dto and dto["transportConfig"] is not None:
        row.transport_config = proxy_core.sanitize_transport_config(dto["transportConfig"])
    for key, value in _normalize_expiry(dto).items():
        setattr(row, key, value)
    row.update_time = utc_now()
    await db.flush()
    await _sync_proxy_to_redis(db, proxy_id)
    await _publish_config_changed()
    return {"success": True}


async def delete_one(db, proxy_id: int) -> dict:
    await require_owned(db, Proxy, proxy_id)
    await db.execute(scoped(delete(ProxyGroupRel).where(ProxyGroupRel.proxy_id == proxy_id), ProxyGroupRel))
    await db.execute(scoped(delete(Proxy).where(Proxy.id == proxy_id), Proxy))
    await redis.hdel(ProxyPoolKeys.configs, str(proxy_id))
    await _publish_config_changed()
    return {"success": True}


async def delete_many(db, ids: list[int]) -> dict:
    if not ids:
        return {"success": True}
    await require_ids(db, Proxy, ids)
    await db.execute(scoped(delete(ProxyGroupRel).where(ProxyGroupRel.proxy_id.in_(ids)), ProxyGroupRel))
    await db.execute(scoped(delete(Proxy).where(Proxy.id.in_(ids)), Proxy))
    if ids:
        await redis.hdel(ProxyPoolKeys.configs, *[str(i) for i in ids])
    await _publish_config_changed()
    return {"success": True}


async def find_all(db, name: str | None, status: int | None, is_healthy: int | None, page_num, page_size) -> tuple[list[dict], int]:
    base = scoped(select(Proxy), Proxy)
    if name:
        base = base.where(Proxy.name.like(f"%{name}%"))
    if status is not None:
        base = base.where(Proxy.status == status)
    if is_healthy is not None:
        base = base.where(Proxy.is_healthy == is_healthy)
    total = (await db.execute(select(func.count()).select_from(base.subquery()))).scalar_one()
    # 无分页参数：返回全量（对齐 NestJS findAll 无 page 时全量）
    if not page_num and not page_size:
        rows = (await db.execute(base.order_by(Proxy.id.desc()))).scalars().all()
        return [_proxy_to_dict(r) for r in rows], total
    skip, take = _skip_take(page_num or 1, page_size or 10)
    rows = (await db.execute(base.order_by(Proxy.id.desc()).offset(skip).limit(take))).scalars().all()
    return [_proxy_to_dict(r) for r in rows], total


async def find_by_id(db, proxy_id: int) -> dict | None:
    row = (await db.execute(scoped(select(Proxy).where(Proxy.id == proxy_id), Proxy))).scalar_one_or_none()
    return _proxy_to_dict(row) if row is not None else None


# ========== 页面初始化数据（代理+分组+关联+健康检查配置+传输配置）==========


async def get_init_data(db, health_config: dict) -> dict:
    proxies = (await db.execute(scoped(select(Proxy).order_by(Proxy.id.desc()), Proxy))).scalars().all()
    groups = (await db.execute(scoped(select(ProxyGroup).order_by(ProxyGroup.sort.asc(), ProxyGroup.id.asc()), ProxyGroup))).scalars().all()
    rels = (await db.execute(scoped(select(ProxyGroupRel), ProxyGroupRel))).scalars().all()
    proxy_groups: dict[int, list[int]] = {}
    for rel in rels:
        proxy_groups.setdefault(rel.proxy_id, []).append(rel.group_id)
    return {
        "proxies": {"rows": [_proxy_to_dict(p) for p in proxies], "total": len(proxies)},
        "groups": {"rows": [_group_to_dict(g) for g in groups]},
        "proxyGroups": proxy_groups,
        "healthCheckConfig": health_config,
        "transportConfig": await get_transport_config(db),
    }


# ========== 路由表状态（管理端读共享 Redis 运行态做展示）==========
# py 不承载数据面，routeTable/fallbackTable 无本地实例，按 Redis 运行态聚合出近似展示值


async def _stats_keys(proxy_ids: list[int]) -> list[str]:
    if not proxy_ids:
        return []
    pipe = redis.pipeline(transaction=False)
    for proxy_id in proxy_ids:
        pipe.zrange(ProxyPoolKeys.stats_keys(proxy_id), 0, -1)
    members = await pipe.execute()
    keys: list[str] = []
    for proxy_id, rows in zip(proxy_ids, members):
        prefix = f"{ProxyPoolKeys.stats_prefix}{proxy_id}:"
        keys.extend(key for key in rows if key.startswith(prefix) and not key.endswith(ProxyPoolKeys.stats_probe_suffix))
    return keys


async def get_route_stats(db) -> dict:
    proxy_ids = list((await db.execute(scoped(select(Proxy.id), Proxy))).scalars().all())
    keys = await _stats_keys(proxy_ids)
    pipe = redis.pipeline(transaction=False)
    for key in keys:
        pipe.exists(key)
    active = await pipe.execute() if keys else []
    keys = [key for key, exists in zip(keys, active) if exists]
    version = int(await redis.get(ProxyPoolKeys.route_version) or 0)
    proxy_states_size = len(keys)
    context_keys = {key[len(ProxyPoolKeys.stats_prefix):].split(":", 1)[1] for key in keys}
    return {
        "workerId": WORKER_ID,
        "version": version,
        # py 无本地路由表，路由条目数以运行态数量近似（数据面才有真实 routeTable）
        "routeTableSize": proxy_states_size,
        "fallbackTableSize": 0,
        "proxyStatesSize": proxy_states_size,
        "contextKeys": sorted(context_keys),
    }


# 单代理 per-context 运行态统计（读共享 Redis 分片，聚合各 worker 分片的 5m 窗口）
async def get_proxy_context_stats(db, proxy_id: int) -> dict:
    await require_owned(db, Proxy, proxy_id)
    stats: list[dict] = []
    keys = await _stats_keys([proxy_id])
    pipe = redis.pipeline(transaction=False)
    for key in keys:
        pipe.hgetall(key)
    shards = await pipe.execute() if keys else []
    now_ms = int(utc_now().timestamp() * 1000)
    for key, shard_map in zip(keys, shards):
        agg = _aggregate_shards(shard_map.values(), now_ms)
        if agg is None:
            continue
        agg["contextKey"] = key[len(f"{ProxyPoolKeys.stats_prefix}{proxy_id}:"):]
        stats.append(agg)
    return {"workerId": WORKER_ID, "stats": stats}


# 聚合一个 stats key 的所有 worker 分片（5m 窗口合并），无活跃分片返回 None
def _aggregate_shards(shard_jsons, now_ms: int) -> dict | None:
    requests = 0
    successes = 0
    total_latency = 0
    weight = 0
    circuit_state = "closed"
    severity = {"closed": 0, "half_open": 1, "open": 2}
    active = False
    for raw in shard_jsons:
        try:
            data = json.loads(raw)
        except Exception:
            continue
        if now_ms - int(data.get("la", 0)) > 120_000:
            continue
        active = True
        weight = max(weight, int(data.get("wt", 0)))
        cb = data.get("cb", {})
        st = cb.get("state", "closed")
        if severity.get(st, 0) > severity.get(circuit_state, 0):
            circuit_state = st
        # 5m 窗口 bucket 聚合
        w5 = data.get("w5", {})
        for b in w5.get("b", []):
            requests += int(b.get("r", 0))
            successes += int(b.get("s", 0))
            total_latency += int(b.get("tl", 0))
    if not active:
        return None
    return {
        "weight": weight,
        "successRate": (successes / requests) if requests > 0 else 1.0,
        "avgLatencyMs": round(total_latency / requests) if requests > 0 else 0,
        "circuitState": circuit_state,
        "requests": requests,
    }


# ========== 全局传输配置 CRUD ==========


async def get_transport_config(db) -> dict:
    row = (await db.execute(config_query(ProxyConfig, _TRANSPORT_CONFIG_KEY))).scalar_one_or_none()
    return (row.config_json if row and row.config_json else {})


async def update_transport_config(db, partial: dict) -> dict:
    await validate_references(db, {"transportConfig": partial})
    row = (await db.execute(config_query(ProxyConfig, _TRANSPORT_CONFIG_KEY))).scalar_one_or_none()
    current = row.config_json if row and row.config_json else {}
    merged = proxy_core.sanitize_transport_config({**current, **proxy_core._filter_defined(partial)}) or {}
    now = utc_now()
    if row is not None:
        row.config_json = merged
        row.update_time = now
    else:
        db.add(ProxyConfig(tenant_id=config_owner(), config_key=_TRANSPORT_CONFIG_KEY, config_value="", description="传输层配置", config_json=merged, create_time=now, update_time=now))
    await db.flush()
    await _publish_config_changed()
    return merged


# ========== 分组管理 ==========


async def find_all_groups(db) -> list[dict]:
    rows = (await db.execute(scoped(select(ProxyGroup).order_by(ProxyGroup.sort.asc(), ProxyGroup.id.asc()), ProxyGroup))).scalars().all()
    return [_group_to_dict(r) for r in rows]


async def create_group(db, dto: dict) -> dict:
    await validate_references(db, dto)
    now = utc_now()
    tc = proxy_core.sanitize_transport_config(dto.get("transportConfig"))
    row = ProxyGroup(
        tenant_id=tenant_context.get_required_tenant_id(),
        name=dto["name"],
        description=dto.get("description"),
        status=dto.get("status") if dto.get("status") is not None else 1,
        sort=dto.get("sort") if dto.get("sort") is not None else 0,
        transport_config=tc,
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.flush()
    await redis.hset(ProxyPoolKeys.groups, str(row.id), json.dumps(_group_config(row)))
    await _publish_config_changed()
    return {"id": row.id}


async def update_group(db, group_id: int, dto: dict) -> dict:
    row = await require_owned(db, ProxyGroup, group_id)
    await validate_references(db, dto)
    if dto.get("name") is not None:
        row.name = dto["name"]
    if dto.get("description") is not None:
        row.description = dto["description"]
    if dto.get("status") is not None:
        row.status = dto["status"]
    if dto.get("sort") is not None:
        row.sort = dto["sort"]
    if "transportConfig" in dto and dto["transportConfig"] is not None:
        row.transport_config = proxy_core.sanitize_transport_config(dto["transportConfig"])
    row.update_time = utc_now()
    await db.flush()
    await redis.hset(ProxyPoolKeys.groups, str(group_id), json.dumps(_group_config(row)))
    await _publish_config_changed()
    return {"success": True}


async def delete_group(db, group_id: int) -> dict:
    await require_owned(db, ProxyGroup, group_id)
    # 受影响代理：更新其 groupIds（Redis configs）
    affected = (await db.execute(scoped(select(ProxyGroupRel.proxy_id).where(ProxyGroupRel.group_id == group_id), ProxyGroupRel))).scalars().all()
    await db.execute(scoped(delete(ProxyGroupRel).where(ProxyGroupRel.group_id == group_id), ProxyGroupRel))
    await db.execute(scoped(delete(ProxyGroup).where(ProxyGroup.id == group_id), ProxyGroup))
    await redis.hdel(ProxyPoolKeys.groups, str(group_id))
    await redis.delete(ProxyPoolKeys.group_members(group_id))
    for pid in set(affected):
        await _sync_proxy_to_redis(db, pid)
    await _publish_config_changed()
    return {"success": True}


# ========== 代理-分组关联 ==========


async def get_proxy_group_ids(db, proxy_id: int) -> list[int]:
    await require_owned(db, Proxy, proxy_id)
    rels = (await db.execute(scoped(select(ProxyGroupRel.group_id).where(ProxyGroupRel.proxy_id == proxy_id), ProxyGroupRel))).scalars().all()
    return list(rels)


async def get_proxies_group_ids(db, proxy_ids: list[int]) -> dict[int, list[int]]:
    if not proxy_ids:
        return {}
    rels = (await db.execute(scoped(select(ProxyGroupRel).where(ProxyGroupRel.proxy_id.in_(proxy_ids)), ProxyGroupRel))).scalars().all()
    result: dict[int, list[int]] = {}
    for rel in rels:
        result.setdefault(rel.proxy_id, []).append(rel.group_id)
    return result


async def set_proxy_groups(db, proxy_id: int, group_ids: list[int]) -> dict:
    await require_owned(db, Proxy, proxy_id)
    unique_ids = list(dict.fromkeys(group_ids))
    await require_ids(db, ProxyGroup, unique_ids)
    old_ids = set((await db.execute(scoped(select(ProxyGroupRel.group_id).where(ProxyGroupRel.proxy_id == proxy_id), ProxyGroupRel))).scalars().all())
    # MySQL: delete + 批量 insert
    await db.execute(scoped(delete(ProxyGroupRel).where(ProxyGroupRel.proxy_id == proxy_id), ProxyGroupRel))
    if unique_ids:
        now = utc_now()
        await db.execute(insert(ProxyGroupRel).values(
            [{"tenant_id": tenant_context.get_required_tenant_id(), "proxy_id": proxy_id, "group_id": g, "create_time": now, "update_time": now} for g in unique_ids]
        ))
    await db.flush()
    # Redis: 只改涉及的分组成员 + 该代理 configs
    new_ids = set(unique_ids)
    for gid in old_ids - new_ids:
        await redis.srem(ProxyPoolKeys.group_members(gid), str(proxy_id))
    for gid in new_ids - old_ids:
        await redis.sadd(ProxyPoolKeys.group_members(gid), str(proxy_id))
    await _sync_proxy_to_redis(db, proxy_id)
    await _publish_config_changed()
    return {"success": True}
