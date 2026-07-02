# 定时任务路由（对齐 NestJS JobController，@Controller('monitor') 下绝对路径 /monitor/job、/monitor/jobLog）
# 静态段 list/run/changeStatus/export 必须声明在 /{jobId}、/{jobIds} 动态段之前，避免被路径参数吞掉
# 权限串照当前收口后的前端/后端约定：job 端点 monitor:job:*；jobLog 同样收口到 monitor:job:query/remove/export
from typing import Optional

from fastapi import APIRouter, Depends, Form, Query
from fastapi.responses import Response
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user, repeat_submit, require_perm
from app.core.redis_keys import AdminKeys
from app.core.response import ApiException, ok, ok_data, ok_page
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.monitor.job import job_service
from app.modules.monitor.job.job_dto import ChangeStatusDto, JobRunDto, JobSaveDto

router = APIRouter()


# 取操作人 userName（登录时缓存在 admin:userName:token:{userId}，对齐 NestJS UserInfoPipe）
async def _oper_name(user: dict) -> str:
    name = await redis.get(AdminKeys.name(user["userId"]))
    return name or ""


# ========== 任务 ==========


# 分页查询任务列表（jobName 模糊，jobGroup/status 精确）
@router.get("/monitor/job/list", dependencies=[Depends(require_perm("monitor:job:query"))])
async def job_list(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    jobName: Optional[str] = None,
    jobGroup: Optional[str] = None,
    status: Optional[str] = None,
):
    query = {
        "pageNum": pageNum,
        "pageSize": pageSize,
        "jobName": jobName,
        "jobGroup": jobGroup,
        "status": status,
    }
    rows, total = await job_service.list_job(db, query)
    return ok_page(rows, total)


# 执行一次（PUT，不抢锁，立即执行并写 job_log；静态段，声明在 /{jobId} 之前）
@router.put("/monitor/job/run", dependencies=[Depends(repeat_submit())])
async def job_run(
    body: JobRunDto,
    user: dict = Depends(require_perm("monitor:job:edit")),
    db: AsyncSession = Depends(get_db),
):
    executed = await job_service.run_once(db, body.jobId)
    if not executed:
        raise ApiException("任务仍在运行，已按禁止并发策略跳过")
    return ok()


# 更改任务状态（PUT；静态段，声明在 /{jobId} 之前）
@router.put("/monitor/job/changeStatus", dependencies=[Depends(repeat_submit())])
async def job_change_status(
    body: ChangeStatusDto,
    user: dict = Depends(require_perm("monitor:job:changeStatus")),
    db: AsyncSession = Depends(get_db),
):
    await job_service.change_status(db, body.jobId, body.status, await _oper_name(user))
    return ok()


# 导出定时任务（xlsx）
@router.post("/monitor/job/export", dependencies=[Depends(require_perm("monitor:job:export")), Depends(repeat_submit())])
async def job_export(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = Form(None),
    pageSize: Optional[int] = Form(None),
    jobName: Optional[str] = Form(None),
    jobGroup: Optional[str] = Form(None),
    status: Optional[str] = Form(None),
):
    query = {
        "pageNum": pageNum or 1,
        "pageSize": pageSize or 10000,
        "jobName": jobName,
        "jobGroup": jobGroup,
        "status": status,
    }
    rows, _ = await job_service.list_job(db, query)
    content = job_service.export_job_xlsx(rows)
    headers = {"Content-Disposition": 'attachment; filename="job.xlsx"'}
    return Response(content=content, media_type="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", headers=headers)


# 通过 id 查询任务（动态段，声明在静态段之后）
@router.get("/monitor/job/{jobId}", dependencies=[Depends(require_perm("monitor:job:query"))])
async def job_one(jobId: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await job_service.get_by_id(db, jobId))


# 新增任务
@router.post("/monitor/job", dependencies=[Depends(repeat_submit())])
async def job_add(
    body: JobSaveDto,
    user: dict = Depends(require_perm("monitor:job:add")),
    db: AsyncSession = Depends(get_db),
):
    name = await _oper_name(user)
    await job_service.create(db, body.model_dump(), name)
    return ok()


# 编辑任务
@router.put("/monitor/job", dependencies=[Depends(repeat_submit())])
async def job_update(
    body: JobSaveDto,
    user: dict = Depends(require_perm("monitor:job:edit")),
    db: AsyncSession = Depends(get_db),
):
    await job_service.update(db, body.model_dump(), await _oper_name(user))
    return ok()


# 删除任务（jobIds 逗号分隔；动态段）
@router.delete("/monitor/job/{jobIds}", dependencies=[Depends(require_perm("monitor:job:remove"))])
async def job_delete(jobIds: str, db: AsyncSession = Depends(get_db)):
    ids = [int(x) for x in jobIds.split(",") if x]
    await job_service.remove(db, ids)
    return ok()


# ========== 任务调度日志 ==========


# 分页查询任务调度日志（jobName 模糊，jobGroup/status 精确，params 日期范围）
@router.get("/monitor/jobLog/list")
async def job_log_list(
    db: AsyncSession = Depends(get_db),
    user: dict = Depends(require_perm("monitor:job:query")),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    jobName: Optional[str] = None,
    jobGroup: Optional[str] = None,
    status: Optional[str] = None,
    beginTime: Optional[str] = Query(None, alias="params[beginTime]"),
    endTime: Optional[str] = Query(None, alias="params[endTime]"),
):
    query = {
        "pageNum": pageNum,
        "pageSize": pageSize,
        "jobName": jobName,
        "jobGroup": jobGroup,
        "status": status,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    rows, total = await job_service.list_job_log(db, query)
    return ok_page(rows, total)


# 清空任务调度日志（静态段，声明在 /{jobLogIds} 之前）
@router.delete("/monitor/jobLog/clean")
async def job_log_clean(db: AsyncSession = Depends(get_db), user: dict = Depends(require_perm("monitor:job:remove"))):
    await job_service.clean_log(db)
    return ok()

@router.post("/monitor/jobLog/export", dependencies=[Depends(repeat_submit())])
async def job_log_export(
    db: AsyncSession = Depends(get_db),
    user: dict = Depends(require_perm("monitor:job:export")),
    pageNum: Optional[int] = Form(None),
    pageSize: Optional[int] = Form(None),
    jobName: Optional[str] = Form(None),
    jobGroup: Optional[str] = Form(None),
    status: Optional[str] = Form(None),
    beginTime: Optional[str] = Form(None, alias="params[beginTime]"),
    endTime: Optional[str] = Form(None, alias="params[endTime]"),
):
    query = {
        "pageNum": pageNum or 1,
        "pageSize": pageSize or 10000,
        "jobName": jobName,
        "jobGroup": jobGroup,
        "status": status,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    rows, _ = await job_service.list_job_log(db, query)
    content = job_service.export_job_log_xlsx(rows)
    headers = {"Content-Disposition": 'attachment; filename="joblog.xlsx"'}
    return Response(content=content, media_type="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", headers=headers)


# 删除任务调度日志（jobLogIds 逗号分隔；动态段）
@router.delete("/monitor/jobLog/{jobLogIds}")
async def job_log_delete(jobLogIds: str, db: AsyncSession = Depends(get_db), user: dict = Depends(require_perm("monitor:job:remove"))):
    ids = [int(x) for x in jobLogIds.split(",") if x]
    await job_service.remove_log(db, ids)
    return ok()
