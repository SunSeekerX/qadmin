# API 日志路由（对齐 NestJS ApiLogController，路径绝对前缀 /infra/api-log）
from typing import Optional

from fastapi import APIRouter, Depends, Query
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import require_perm
from app.common.oper_log import oper_log
from app.core.response import ok, ok_page
from app.db.session import get_db
from app.modules.infra.api_log import api_log_service

router = APIRouter()


# 分页查询访问日志（requestUrl 模糊，userId 精确，params 日期范围按 create_time）
@router.get("/infra/api-log/access/list", dependencies=[Depends(require_perm("infra:api-access-log:query"))])
async def access_list(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    requestUrl: Optional[str] = None,
    userId: Optional[int] = None,
    beginTime: Optional[str] = Query(None, alias="params[beginTime]"),
    endTime: Optional[str] = Query(None, alias="params[endTime]"),
):
    query = {
        "pageNum": pageNum,
        "pageSize": pageSize,
        "requestUrl": requestUrl,
        "userId": userId,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    rows, total = await api_log_service.access_list(db, query)
    return ok_page(rows, total)


# 分页查询错误日志（requestUrl 模糊，processStatus 精确）
@router.get("/infra/api-log/error/list", dependencies=[Depends(require_perm("infra:api-error-log:query"))])
async def error_list(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    requestUrl: Optional[str] = None,
    processStatus: Optional[str] = None,
):
    query = {
        "pageNum": pageNum,
        "pageSize": pageSize,
        "requestUrl": requestUrl,
        "processStatus": processStatus,
    }
    rows, total = await api_log_service.error_list(db, query)
    return ok_page(rows, total)


# 更新错误日志处理状态（1已处理 2已忽略，status 走查询参数）
@router.put("/infra/api-log/error/{id}/process", dependencies=[Depends(require_perm("infra:api-error-log:edit")), Depends(oper_log("API错误日志", "3"))])
async def process(id: int, status: str = Query(...), db: AsyncSession = Depends(get_db)):
    await api_log_service.update_error_process(db, id, status)
    return ok()


# 清空访问日志
@router.delete("/infra/api-log/access/clean", dependencies=[Depends(require_perm("infra:api-access-log:remove")), Depends(oper_log("API访问日志", "9"))])
async def clean(db: AsyncSession = Depends(get_db)):
    await api_log_service.clean_access(db)
    return ok()
