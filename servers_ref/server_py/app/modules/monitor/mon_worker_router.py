# 进程监控路由（Go/Rust 独有域，对齐 server_go routes.go monitor 段）
# 端点逐字照 Go：均 GET，权限 monitor:resource:list，响应壳 Go 风格 ok_data（Go response.Ok(c,data)）
from typing import Optional

from fastapi import APIRouter, Depends, Query

from app.common.deps import require_perm
from app.core.response import ok_data
from app.modules.monitor import mon_worker_service, mon_worker_stream

router = APIRouter()
router.add_api_route("/monitor/dashboard/worker-stream", mon_worker_stream.worker_stream, methods=["GET"])


# GET /monitor/worker/list —— 在线 worker 列表
@router.get("/monitor/worker/list", dependencies=[Depends(require_perm("monitor:resource:list"))])
async def worker_list():
    return ok_data(await mon_worker_service.get_worker_list())


# GET /monitor/worker/metrics —— 聚合所有在线 worker 指标 {workers,metrics,slots}
@router.get("/monitor/worker/metrics", dependencies=[Depends(require_perm("monitor:resource:list"))])
async def worker_metrics():
    return ok_data(await mon_worker_service.get_all_worker_metrics())


# GET /monitor/worker/trends —— 趋势数据，按 workerId 查询参数路由（空/自身/单 ID 返回对象，all 返回映射）
@router.get("/monitor/worker/trends", dependencies=[Depends(require_perm("monitor:resource:list"))])
async def worker_trends(workerId: Optional[str] = Query(None)):
    return ok_data(await mon_worker_service.get_worker_trends(workerId or ""))
