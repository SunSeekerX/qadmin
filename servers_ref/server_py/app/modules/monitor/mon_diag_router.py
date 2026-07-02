# AI 诊断公开通道路由（持 diag key 免登录访问；对齐 NestJS MonDiagController）
# Key 走请求头 X-Diag-Key（不进 URL 避免泄露到历史/代理日志）；公开通道默认关(env)，未开时全部 404，开但 key 无效 401
# 公开通道只采本进程(无 worker 路由)，故 cpu-profile 直接调 service 不走总线
from typing import Optional

from fastapi import APIRouter, Depends, Header
from sqlalchemy.ext.asyncio import AsyncSession

from app.core.response import ok_data
from app.db.session import get_db
from app.modules.monitor import mon_diagnostics_service

router = APIRouter()


# GET /monitor/diag/index — 自描述入口：列出全部诊断端点
@router.get("/monitor/diag/index")
async def index(x_diag_key: Optional[str] = Header(None), db: AsyncSession = Depends(get_db)):
    await mon_diagnostics_service.assert_diag_key(db, x_diag_key)
    return ok_data({
        "service": "qadmin 系统性能诊断接口（Python worker 进程内视角）",
        "usage": "所有端点都在请求头带 X-Diag-Key:<诊断Key>。endpoints[].path 是相对本入口(index) URL 的同级端点名，把入口 URL 末段 index 替换成该 path 即为完整地址。多 worker 部署下请求随机落在某个 worker，响应中的 workerId 标识来源",
        "endpoints": [
            {"path": "report", "desc": "综合诊断报告(JSON)：实时 CPU%/事件循环延迟、进程指标、Redis 慢查询。排查问题先看这个"},
            {"path": "cpu-profile?seconds=10&top=30", "desc": "CPU 采样(cProfile，阻塞 seconds 秒后返回)：函数级自身耗时占比+源码位置。seconds 1-60；加 &format=raw 返回全函数原始耗时"},
            {"path": "realtime", "desc": "1 秒窗口实测：真实 CPU%、事件循环延迟(ms)、内存"},
        ],
    })


# GET /monitor/diag/report — AI 综合诊断报告
@router.get("/monitor/diag/report")
async def report(x_diag_key: Optional[str] = Header(None), db: AsyncSession = Depends(get_db)):
    await mon_diagnostics_service.assert_diag_key(db, x_diag_key)
    return ok_data(await mon_diagnostics_service.get_ai_report())


# GET /monitor/diag/cpu-profile — CPU 采样（仅本进程）
@router.get("/monitor/diag/cpu-profile")
async def cpu_profile(
    x_diag_key: Optional[str] = Header(None),
    seconds: Optional[str] = None,
    top: Optional[str] = None,
    format: Optional[str] = None,
    db: AsyncSession = Depends(get_db),
):
    await mon_diagnostics_service.assert_diag_key(db, x_diag_key)
    sec = min(60, max(1, _parse_int(seconds, 10)))
    top_n = min(200, max(1, _parse_int(top, 30)))
    return ok_data(await mon_diagnostics_service.run_cpu_profile(sec, top_n, format == "raw"))


# GET /monitor/diag/realtime — 实时运行指标
@router.get("/monitor/diag/realtime")
async def realtime(x_diag_key: Optional[str] = Header(None), db: AsyncSession = Depends(get_db)):
    await mon_diagnostics_service.assert_diag_key(db, x_diag_key)
    return ok_data(await mon_diagnostics_service.get_realtime_stats())


def _parse_int(value: Optional[str], default: int) -> int:
    try:
        return int(value) if value else default
    except (ValueError, TypeError):
        return default
