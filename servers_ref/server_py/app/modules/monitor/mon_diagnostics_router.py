# 性能诊断管理端路由（JWT + 权限 monitor:diagnostics:list；敏感运维面，密钥端点额外锁超管）
# 对齐 NestJS MonDiagnosticsController：cpu-profile(可指定 worker 经总线采样) / workers / realtime / report / diag-key(读/重置)
from typing import Optional

from fastapi import APIRouter, Depends
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import require_perm, require_roles
from app.core.response import ok_data
from app.db.session import get_db
from app.modules.monitor import mon_diag_profile_bus, mon_diagnostics_service

router = APIRouter()


# GET /monitor/diagnostics/cpu-profile — CPU 采样（seconds 1-60, top 1-200, format=raw 附原始, worker 指定目标进程）
@router.get("/monitor/diagnostics/cpu-profile", dependencies=[Depends(require_perm("monitor:diagnostics:list"))])
async def cpu_profile(
    seconds: Optional[str] = None,
    top: Optional[str] = None,
    format: Optional[str] = None,
    worker: Optional[str] = None,
):
    sec = min(60, max(1, _parse_int(seconds, 10)))
    top_n = min(200, max(1, _parse_int(top, 30)))
    return ok_data(await mon_diag_profile_bus.dispatch(worker or None, sec, top_n, format == "raw"))


# GET /monitor/diagnostics/workers — 在线 worker 列表（供采样选择目标进程）
@router.get("/monitor/diagnostics/workers", dependencies=[Depends(require_perm("monitor:diagnostics:list"))])
async def list_workers():
    return ok_data(await mon_diag_profile_bus.list_workers())


# GET /monitor/diagnostics/realtime — 实时运行指标（1 秒窗口实测 CPU%/事件循环延迟）
@router.get("/monitor/diagnostics/realtime", dependencies=[Depends(require_perm("monitor:diagnostics:list"))])
async def realtime():
    return ok_data(await mon_diagnostics_service.get_realtime_stats())


# GET /monitor/diagnostics/report — AI 综合诊断报告（与 /monitor/diag/report 同款）
@router.get("/monitor/diagnostics/report", dependencies=[Depends(require_perm("monitor:diagnostics:list"))])
async def report():
    return ok_data(await mon_diagnostics_service.get_ai_report())


# GET /monitor/diagnostics/diag-key — 获取 AI 诊断 Key（密钥敏感，锁超管）
@router.get("/monitor/diagnostics/diag-key", dependencies=[Depends(require_roles("admin"))])
async def get_diag_key(db: AsyncSession = Depends(get_db)):
    return ok_data({"key": await mon_diagnostics_service.get_diag_key(db)})


# POST /monitor/diagnostics/diag-key/regenerate — 生成/重置 AI 诊断 Key（密钥敏感，锁超管）
@router.post("/monitor/diagnostics/diag-key/regenerate", dependencies=[Depends(require_roles("admin"))])
async def regenerate_diag_key(db: AsyncSession = Depends(get_db)):
    return ok_data({"key": await mon_diagnostics_service.regenerate_diag_key(db)})


# 解析查询参数为 int，非法/缺失回退默认（外部输入边界，对齐 NestJS parseInt(x)||default）
def _parse_int(value: Optional[str], default: int) -> int:
    try:
        return int(value) if value else default
    except (ValueError, TypeError):
        return default
