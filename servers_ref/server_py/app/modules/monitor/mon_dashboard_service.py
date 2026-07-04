# 仪表盘聚合服务（单接口聚合 server/mysql/redis/clickhouse/process/cluster，对齐 NestJS mon_dashboard.controller getAll）
# 逐子系统容错降级：单个子系统采集异常返回 fallback 不拖垮整体，并打完整堆栈暴露失败项
# 各子系统能力直接复用本端已有实现：server/mysql/redis/process 取 mon_server_service，cluster 取 mon_worker_service
# clickhouse 槽位：server_py 无 CH，固定返回 connected:False fallback（对齐 NestJS 容错语义）
from typing import Any, Awaitable, Callable

from sqlalchemy.ext.asyncio import AsyncSession

from app.log import get_logger
from app.modules.monitor import mon_server_service, mon_worker_service

logger = get_logger("dashboard")


# 单子系统采集兜底：异常时打完整堆栈 + 返回 fallback（对齐 NestJS getAll 内 safe）
async def _safe(fn: Callable[[], Awaitable[Any]], fallback: Any, label: str) -> Any:
    try:
        return await fn()
    except Exception:
        logger.exception(f"{label} 采集失败")
        return fallback


# clickhouse 槽位 fallback：server_py 不接 CH，固定不可用（字段与 NestJS getOverview fallback 逐字对齐）
def _clickhouse_fallback() -> dict:
    return {
        "connected": False,
        "version": "",
        "database": "",
        "uptime": "",
        "tableCount": 0,
        "totalRows": 0,
        "totalBytes": 0,
        "topTables": [],
    }


# 仪表盘全量聚合（单接口）：server 段聚合 cpu/mem/sys/sysFiles/node，其余子系统各自闭环
async def get_all(db: AsyncSession) -> dict:
    server = await _safe(mon_server_service.get_server_info, {}, "server")
    mysql_status = await _safe(lambda: mon_server_service.get_mysql_status(db), {}, "mysql")
    redis_info = await _safe(
        mon_server_service.get_redis_info,
        {"info": {}, "commandStats": [], "dbSize": 0},
        "redis",
    )
    clickhouse = await _safe(
        lambda: _async_clickhouse(),
        _clickhouse_fallback(),
        "clickhouse",
    )
    process_info = await _safe(lambda: _async_process(), {}, "process")
    cluster = await _safe(
        mon_worker_service.get_all_worker_metrics,
        {"workers": [], "metrics": {}, "slots": {}},
        "cluster",
    )
    return {
        "server": server,
        "mysql": mysql_status,
        "redis": redis_info,
        "clickhouse": clickhouse,
        "process": process_info,
        "cluster": cluster,
    }


# CH 无连接，直接返回 fallback（包成 async 走统一 _safe 通道）
async def _async_clickhouse() -> dict:
    return _clickhouse_fallback()


# 本进程指标是同步函数，包成 async 走统一 _safe 通道
async def _async_process() -> dict:
    return mon_server_service.get_process_info()
