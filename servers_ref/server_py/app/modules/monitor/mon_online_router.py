# 在线用户路由（对齐 NestJS OnlineController + Go routes monitor 段，绝对 /monitor/online 路径）
from typing import Optional

from fastapi import APIRouter, Depends

from app.common.deps import require_perm
from app.common.oper_log import oper_log
from app.core.response import ok, ok_page
from app.modules.monitor import mon_online_service

router = APIRouter()


# 在线用户列表（支持 ipaddr/userName 过滤，响应壳照 NestJS 平铺 rows/total）
@router.get("/monitor/online/list", dependencies=[Depends(require_perm("monitor:online:query"))])
async def list_online(ipaddr: Optional[str] = None, userName: Optional[str] = None):
    rows, total = await mon_online_service.list_online(ipaddr or "", userName or "")
    return ok_page(rows, total)


# 强制退出（tokenKey 含冒号，用 path 转换器整体捕获；NestJS deletOnline 返回空壳 ok()）
@router.delete("/monitor/online/{tokenKey:path}", dependencies=[Depends(require_perm("monitor:online:forceLogout")), Depends(oper_log("在线用户", "8"))])
async def force_logout(tokenKey: str):
    await mon_online_service.force_logout(tokenKey)
    return ok()
