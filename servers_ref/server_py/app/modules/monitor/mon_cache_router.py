# 缓存监控路由（Go/Rust 独有域，路径逐字对齐 server_go routes.go 的 monitor cache 段）
# 响应壳照 Go：Ok(data)→ok_data(data)；OkMsg(c,"ok")→ok(msg="ok")
# 静态路径 getNames 必须声明在 getKeys/{cacheName} 之前，避免被路径参数吞掉
from fastapi import APIRouter, Depends

from app.common.deps import require_perm
from app.core.response import ok, ok_data
from app.modules.monitor import mon_cache_service

router = APIRouter()


# 缓存概览（Redis INFO + DBSIZE + 命中统计）
@router.get("/monitor/cache", dependencies=[Depends(require_perm("monitor:cache:list"))])
async def cache_overview():
    return ok_data(await mon_cache_service.get_redis_info_payload())


# 预设缓存分组名（workers / admin）
@router.get("/monitor/cache/getNames", dependencies=[Depends(require_perm("monitor:cache:list"))])
async def cache_names():
    return ok_data(mon_cache_service.get_cache_names())


# 按分组取键列表（scan 按前缀）
@router.get("/monitor/cache/getKeys/{cacheName}", dependencies=[Depends(require_perm("monitor:cache:list"))])
async def cache_keys(cacheName: str):
    return ok_data(await mon_cache_service.get_cache_keys(cacheName))


# 取单键值（cacheKey 含冒号/斜杠，用 path 转换器接收）
@router.get(
    "/monitor/cache/getValue/{cacheName}/{cacheKey:path}",
    dependencies=[Depends(require_perm("monitor:cache:list"))],
)
async def cache_value(cacheName: str, cacheKey: str):
    return ok_data(await mon_cache_service.get_cache_value(cacheName, cacheKey))


# 清理整个分组（scan 删除所有匹配键）
@router.delete(
    "/monitor/cache/clearCacheName/{cacheName}",
    dependencies=[Depends(require_perm("monitor:cache:remove"))],
)
async def clear_cache_name(cacheName: str):
    await mon_cache_service.clear_cache_name(cacheName)
    return ok(msg="ok")


# 清理全部缓存（scan 删除本服务全部 key 前缀）—— 声明在 clearCacheKey 之前，避免被 path 参数吞掉
@router.delete("/monitor/cache/clearCacheAll", dependencies=[Depends(require_perm("monitor:cache:remove"))])
async def clear_cache_all():
    await mon_cache_service.clear_cache_all()
    return ok(msg="ok")


# 清理单键（cacheKey 含冒号/斜杠，用 path 转换器接收）
@router.delete(
    "/monitor/cache/clearCacheKey/{cacheKey:path}",
    dependencies=[Depends(require_perm("monitor:cache:remove"))],
)
async def clear_cache_key(cacheKey: str):
    await mon_cache_service.clear_cache_key(cacheKey)
    return ok(msg="ok")
