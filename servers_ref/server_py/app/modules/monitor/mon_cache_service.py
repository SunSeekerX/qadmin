# 缓存监控服务（Go/Rust 独有域，NestJS 无；以 server_go monitor cache handlers / Rust mod_monitor 为准）
# 纯 Redis 域无 DB：INFO 概览 + 预设分组名 + scan 按前缀取键 + 取值 + scan 删除（禁 KEYS）
import json

from app.common.error_code import biz_error
from app.core.response import ApiException
from app.infra.redis import redis

# 分组前缀逐字对齐 NestJS（全 qadmin: 前缀，redis_keys.py）：
# - worker/快照系列：qadmin:workers / qadmin:worker:* / qadmin:sys:mem_snapshot
# - 鉴权/配置/字典/验证码系列与 NestJS 同库共用：qadmin:admin:* / qadmin:captcha:* / qadmin:sys:*
_ADMIN_PREFIX = "qadmin:admin:"
_CAPTCHA_PREFIX = "qadmin:captcha:"
_SYS_PREFIX = "qadmin:sys:"
_WORKERS_KEY = "qadmin:workers"
_WORKER_PREFIX = "qadmin:worker:"


# 缓存分组 -> SCAN 模式集合（对齐 Go monitorCachePatterns 语义，cacheName 大小写不敏感）
def _cache_patterns(cache_name: str) -> list[str]:
    name = (cache_name or "").lower()
    if name == "workers":
        return [_WORKERS_KEY, f"{_WORKER_PREFIX}*"]
    if name == "admin":
        return [f"{_ADMIN_PREFIX}*", f"{_CAPTCHA_PREFIX}*", f"{_SYS_PREFIX}*"]
    return []


# 单键读/删的前缀白名单（对齐 NestJS assertCacheKey）：cacheKey 必须落在某分组前缀下，
# 否则拒绝——防绕过分组 scan 路径直接读/删任意 key（如他人会话 token、cron 锁、worker 运行态）
_ALLOWED_KEY_PREFIXES = (_WORKERS_KEY, _WORKER_PREFIX, _ADMIN_PREFIX, _CAPTCHA_PREFIX, _SYS_PREFIX)


def _assert_cache_key(cache_key: str) -> None:
    if not cache_key or not any(cache_key.startswith(prefix) for prefix in _ALLOWED_KEY_PREFIXES):
        raise biz_error("FORBIDDEN")


# 解析 Redis INFO 文本为 dict（跳过空行与 # 注释，按首个冒号切分，对齐 Go parseRedisInfo）
def _parse_redis_info(info: str) -> dict[str, str]:
    result: dict[str, str] = {}
    for raw_line in info.splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split(":", 1)
        if len(parts) == 2:
            result[parts[0]] = parts[1]
    return result


# Redis 概览：DBSIZE + 命中统计 + INFO 明细（对齐 Go GetRedisInfoPayload 字段与命名）
async def get_redis_info_payload() -> dict:
    db_size = await redis.dbsize()
    info_str = await redis.info()
    # redis.asyncio 的 info() 直接返回已解析 dict（decode_responses=True）；统一转成字符串映射口径
    if isinstance(info_str, dict):
        info_map = {str(k): str(v) for k, v in info_str.items()}
    else:
        info_map = _parse_redis_info(info_str)

    hits = int(info_map["keyspace_hits"]) if info_map.get("keyspace_hits") else 0
    misses = int(info_map["keyspace_misses"]) if info_map.get("keyspace_misses") else 0
    command_stats = [
        {"name": "命中成功", "value": hits},
        {"name": "命中失败", "value": misses},
    ]

    max_mem = info_map.get("maxmemory_human")
    if not max_mem:
        max_mem = "0B"

    # INFO 明细键集与 Go RedisInfoDetail 逐字对齐（缺失键回退空串，对齐 Go map 取值口径）
    info_detail = {
        "redis_version": info_map.get("redis_version", ""),
        "redis_mode": info_map.get("redis_mode", ""),
        "tcp_port": info_map.get("tcp_port", ""),
        "connected_clients": info_map.get("connected_clients", ""),
        "uptime_in_days": info_map.get("uptime_in_days", ""),
        "used_memory_human": info_map.get("used_memory_human", ""),
        "used_cpu_user_children": info_map.get("used_cpu_user_children", ""),
        "maxmemory_human": max_mem,
        "aof_enabled": info_map.get("aof_enabled", ""),
        "rdb_last_bgsave_status": info_map.get("rdb_last_bgsave_status", ""),
        "instantaneous_input_kbps": info_map.get("instantaneous_input_kbps", ""),
        "instantaneous_output_kbps": info_map.get("instantaneous_output_kbps", ""),
    }

    return {"dbSize": db_size, "commandStats": command_stats, "info": info_detail}


# 预设缓存分组名（对齐 Go CacheNames：workers / admin，cacheName 与 remark 同值）
def get_cache_names() -> list[dict]:
    return [{"cacheName": name, "remark": name} for name in ("workers", "admin")]


# 按分组用 scan_iter 收集键（多模式去重；分组不存在返回空列表，禁 KEYS）
async def get_cache_keys(cache_name: str) -> list[str]:
    patterns = _cache_patterns(cache_name)
    if not patterns:
        return []
    key_set: set[str] = set()
    for pattern in patterns:
        async for key in redis.scan_iter(match=pattern, count=200):
            key_set.add(key)
    return list(key_set)


# 取单键值：按类型分发（string/hash/list/set/zset），其余回退类型名（对齐 Go CacheValue）
async def get_cache_value(cache_name: str, cache_key: str) -> dict:
    if not cache_name or not cache_key:
        raise ApiException("参数错误")
    _assert_cache_key(cache_key)
    value_type = await redis.type(cache_key)
    if value_type == "none":
        raise ApiException("缓存不存在")

    if value_type == "string":
        cache_value = await redis.get(cache_key)
    elif value_type == "hash":
        cache_value = json.dumps(await redis.hgetall(cache_key), ensure_ascii=False, indent=2)
    elif value_type == "list":
        # 对齐 Go LRange 0-99（前 100 项）
        cache_value = json.dumps(await redis.lrange(cache_key, 0, 99), ensure_ascii=False, indent=2)
    elif value_type == "set":
        # smembers 返回 Python set，json.dumps 不能序列化 set，必须转 list（对齐 Go SMembers []string）
        cache_value = json.dumps(list(await redis.smembers(cache_key)), ensure_ascii=False, indent=2)
    elif value_type == "zset":
        # 对齐 Go ZRangeWithScores 0-99：go-redis v8 redis.Z 无 json tag，序列化为 {"Score","Member"} 大写字段
        # withscores 在 decode_responses=True 下返回 [(member, score)] 元组
        zset_pairs = await redis.zrange(cache_key, 0, 99, withscores=True)
        zset_value = [{"Score": score, "Member": member} for member, score in zset_pairs]
        cache_value = json.dumps(zset_value, ensure_ascii=False, indent=2)
    else:
        cache_value = value_type

    return {"cacheName": cache_name, "cacheKey": cache_key, "cacheValue": cache_value}


# 按分组 scan_iter 删除所有匹配键（分组不存在直接返回成功，禁 KEYS）
async def clear_cache_name(cache_name: str) -> None:
    patterns = _cache_patterns(cache_name)
    if not patterns:
        return
    for pattern in patterns:
        keys_to_delete: list[str] = []
        async for key in redis.scan_iter(match=pattern, count=200):
            keys_to_delete.append(key)
        if keys_to_delete:
            await redis.delete(*keys_to_delete)


# 删除单个键（对齐 Go ClearCacheKey；前缀白名单防删任意 key，对齐 NestJS assertCacheKey）
async def clear_cache_key(cache_key: str) -> None:
    _assert_cache_key(cache_key)
    await redis.delete(cache_key)


# 删除全部缓存：只清登录态/配置缓存前缀（admin/captcha/sys），排除 workers/lock 等运行态协同 key
# 对齐 NestJS/Go clearCacheAll——清 worker 注册会误删其他后端 worker，破坏跨端监控聚合
async def clear_cache_all() -> None:
    keys_to_delete: list[str] = []
    for pattern in (f"{_ADMIN_PREFIX}*", f"{_CAPTCHA_PREFIX}*", f"{_SYS_PREFIX}*"):
        async for key in redis.scan_iter(match=pattern, count=500):
            keys_to_delete.append(key)
    if keys_to_delete:
        await redis.delete(*keys_to_delete)
