# 资源趋势路由（Go/Rust 独有域，路径照 server_go routes.go 的 monitor/resource 段逐字）
# 四个端点权限串均为 monitor:resource:list；响应壳照 Go Ok(data) -> ok_data(data)
from typing import Optional

from fastapi import APIRouter, Depends, Query
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import require_perm
from app.core.response import ok_data
from app.db.session import get_db
from app.modules.monitor import mon_resource_service

router = APIRouter()


# 最新表大小快照（无快照回退 information_schema 实时查）
@router.get("/monitor/resource/table-sizes", dependencies=[Depends(require_perm("monitor:resource:list"))])
async def get_table_sizes(db: AsyncSession = Depends(get_db)):
    return ok_data(await mon_resource_service.get_latest_table_sizes(db))


# 指定表大小趋势（days 默认 7）
@router.get("/monitor/resource/table-sizes/trend", dependencies=[Depends(require_perm("monitor:resource:list"))])
async def get_table_size_trend(
    db: AsyncSession = Depends(get_db),
    tableName: Optional[str] = None,
    days: int = Query(7, ge=1),
):
    return ok_data(await mon_resource_service.get_table_size_trend(db, tableName or "", days))


# 最新 Redis 内存快照（无快照现场采样当前点）
@router.get("/monitor/resource/redis-memory", dependencies=[Depends(require_perm("monitor:resource:list"))])
async def get_redis_memory(db: AsyncSession = Depends(get_db)):
    return ok_data(await mon_resource_service.get_latest_redis_memory(db))


# Redis 内存历史（仅汇总，limit 默认 24）
@router.get("/monitor/resource/redis-memory/history", dependencies=[Depends(require_perm("monitor:resource:list"))])
async def get_redis_memory_history(limit: int = Query(24)):
    return ok_data(await mon_resource_service.get_redis_memory_history(limit))
