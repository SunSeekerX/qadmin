# 服务监控路由（绝对路径 /monitor/server，服务器信息；属敏感运维面，需 monitor:server:query）
# 响应对齐 NestJS：单对象走 ok_data（前端读 res.data.cpu/mem/sys/sysFiles/node）
from fastapi import APIRouter, Depends

from app.common.deps import require_perm
from app.core.response import ok_data
from app.modules.monitor import mon_server_service

router = APIRouter()


# GET /monitor/server — 服务器信息（CPU/内存/系统/磁盘/运行时）
@router.get("/monitor/server", dependencies=[Depends(require_perm("monitor:server:query"))])
async def get_server():
    data = await mon_server_service.get_server_info()
    return ok_data(data)
