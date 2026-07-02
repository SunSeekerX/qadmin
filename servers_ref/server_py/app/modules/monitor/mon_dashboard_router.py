# 仪表盘路由（绝对路径 /monitor/dashboard，单接口聚合；属敏感运维面，需 monitor:dashboard:query）
# 响应风格对齐 NestJS：单对象聚合直接走 ok_data（前端 dashboard.vue 读 res.data.server/mysql/redis/clickhouse/process/cluster）
from fastapi import APIRouter, Depends
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import require_perm
from app.core.response import ok_data
from app.db.session import get_db
from app.modules.monitor import mon_dashboard_service

router = APIRouter()


# GET /monitor/dashboard — 仪表盘全量聚合（server/mysql/redis/clickhouse/process/cluster），逐子系统容错降级
@router.get("/monitor/dashboard", dependencies=[Depends(require_perm("monitor:dashboard:query"))])
async def get_dashboard(db: AsyncSession = Depends(get_db)):
    data = await mon_dashboard_service.get_all(db)
    return ok_data(data)
