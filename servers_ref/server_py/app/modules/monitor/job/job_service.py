# 定时任务服务：对齐 NestJS JobService
# job 全局表（无 tenant_id，调度按 tenant_scope 字段区分系统级/按租户）；job_log 仅 create_time
# 调度执行逻辑在 job_scheduler.py，本文件只做 CRUD + 日志查询/清理 + 手动执行一次
from datetime import timedelta
from io import BytesIO

from openpyxl import Workbook
from sqlalchemy import delete, func, select

from app.core.response import ApiException
from app.libs import format_biz_time, parse_time_string, utc_now
from app.modules.monitor.job.job_entities import Job, JobLog


# 校验 invoke_target 解析出的 handler 名已在调度器注册（新增/编辑保存时拒非法目标，对齐 NestJS analysisinvokeTarget）
def _validate_invoke_target(invoke_target: str) -> None:
    from app.modules.monitor.job import job_scheduler

    name, _ = job_scheduler._parse_invoke_target(invoke_target or "")
    if name not in job_scheduler._JOB_REGISTRY:
        raise ApiException("调用目标未注册: " + (invoke_target or ""))


# 任务行 -> 平铺 dict（对齐 NestJS 直接返回实体）
def _job_to_dict(row: Job) -> dict:
    return {
        "jobId": row.job_id,
        "jobName": row.job_name,
        "jobGroup": row.job_group,
        "invokeTarget": row.invoke_target,
        "cronExpression": row.cron_expression,
        "misfirePolicy": row.misfire_policy,
        "concurrent": row.concurrent,
        "status": row.status,
        "tenantScope": row.tenant_scope,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 任务日志行 -> 平铺 dict
def _log_to_dict(row: JobLog) -> dict:
    return {
        "jobLogId": row.job_log_id,
        "jobName": row.job_name,
        "jobGroup": row.job_group,
        "invokeTarget": row.invoke_target,
        "jobMessage": row.job_message,
        "status": row.status,
        "exceptionInfo": row.exception_info,
        "createTime": row.create_time,
    }


# ========== 任务 ==========

# 分页查询任务列表（jobName 模糊，jobGroup/status 精确，createTime 升序）
async def list_job(db, query: dict) -> tuple[list[dict], int]:
    conditions = []
    if query.get("jobName"):
        conditions.append(Job.job_name.like(f"%{query['jobName']}%"))
    if query.get("jobGroup"):
        conditions.append(Job.job_group == query["jobGroup"])
    if query.get("status"):
        conditions.append(Job.status == query["status"])

    total = (await db.execute(select(func.count()).select_from(Job).where(*conditions))).scalar_one()
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    stmt = (
        select(Job)
        .where(*conditions)
        .order_by(Job.create_time.asc())
        .offset((page_num - 1) * page_size)
        .limit(page_size)
    )
    rows = (await db.execute(stmt)).scalars().all()
    return [_job_to_dict(row) for row in rows], total


# 按 id 查单条任务
async def get_by_id(db, job_id: int) -> dict | None:
    row = (await db.execute(select(Job).where(Job.job_id == job_id))).scalar_one_or_none()
    return _job_to_dict(row) if row else None


# 新增任务（时间显式控制）
async def create(db, dto: dict, oper: str) -> None:
    _validate_invoke_target(dto["invokeTarget"])
    now = utc_now()
    row = Job(
        job_name=dto["jobName"],
        job_group=dto.get("jobGroup") or "DEFAULT",
        invoke_target=dto["invokeTarget"],
        cron_expression=dto.get("cronExpression") or "",
        misfire_policy=dto.get("misfirePolicy") or "3",
        concurrent=dto.get("concurrent") or "1",
        status=dto.get("status") or "0",
        tenant_scope=dto.get("tenantScope") or "0",
        remark=dto.get("remark") or "",
        create_by=oper,
        update_by=oper,
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.flush()


# 编辑任务（update_time 显式控制）
async def update(db, dto: dict, oper: str) -> None:
    _validate_invoke_target(dto["invokeTarget"])
    row = (await db.execute(select(Job).where(Job.job_id == dto["jobId"]))).scalar_one_or_none()
    if not row:
        return
    row.job_name = dto["jobName"]
    row.job_group = dto.get("jobGroup") or "DEFAULT"
    row.invoke_target = dto["invokeTarget"]
    row.cron_expression = dto.get("cronExpression") or ""
    row.misfire_policy = dto.get("misfirePolicy") or "3"
    row.concurrent = dto.get("concurrent") or "1"
    row.status = dto.get("status") or "0"
    row.tenant_scope = dto.get("tenantScope") or "0"
    if dto.get("remark") is not None:
        row.remark = dto["remark"]
    row.update_by = oper
    row.update_time = utc_now()
    await db.flush()


# 仅改状态（下一次 tick 自动按新状态调度，对齐 NestJS changeStatus）
async def change_status(db, job_id: int, status: str, oper: str) -> None:
    await db.execute(
        Job.__table__.update()
        .where(Job.job_id == job_id)
        .values(status=status, update_by=oper, update_time=utc_now())
    )


# 按 id 数组删除任务
async def remove(db, ids: list[int]) -> None:
    if not ids:
        return
    await db.execute(delete(Job).where(Job.job_id.in_(ids)))


# 手动执行一次（用户触发，不抢锁；委托调度器的执行器写 job_log）
async def run_once(db, job_id: int) -> bool:
    from app.modules.monitor.job import job_scheduler

    job = await get_by_id(db, job_id)
    if not job:
        raise ApiException("任务不存在")
    name, _ = job_scheduler._parse_invoke_target(job["invokeTarget"])
    if name not in job_scheduler._JOB_REGISTRY:
        raise ApiException("该任务的 handler 未注册，无法执行")
    return await job_scheduler.run_job(db, job)


def export_job_xlsx(rows: list[dict]) -> bytes:
    wb = Workbook()
    ws = wb.active
    ws.title = "Sheet1"
    ws.append(["任务名称", "任务组名", "调用目标字符串", "cron执行表达式", "计划执行错误策略", "状态", "创建时间", "创建人", "备注"])
    for row in rows:
        misfire = row.get("misfirePolicy") or "3"
        ws.append([
            row.get("jobName") or "",
            row.get("jobGroup") or "",
            row.get("invokeTarget") or "",
            row.get("cronExpression") or "",
            {"1": "立即执行", "2": "执行一次"}.get(misfire, "放弃执行"),
            "正常" if (row.get("status") or "0") == "0" else "暂停",
            format_biz_time(row["createTime"]) if row.get("createTime") else "",
            row.get("createBy") or "",
            row.get("remark") or "",
        ])
    buf = BytesIO()
    wb.save(buf)
    wb.close()
    return buf.getvalue()


# ========== 任务日志 ==========

# 分页查询任务调度日志（jobName 模糊，jobGroup/status 精确，params 日期范围按 create_time）
async def list_job_log(db, query: dict) -> tuple[list[dict], int]:
    conditions = []
    if query.get("jobName"):
        conditions.append(JobLog.job_name.like(f"%{query['jobName']}%"))
    if query.get("jobGroup"):
        conditions.append(JobLog.job_group == query["jobGroup"])
    if query.get("status"):
        conditions.append(JobLog.status == query["status"])
    params = query.get("params")
    if params and params.get("beginTime") and params.get("endTime"):
        begin = parse_time_string(params["beginTime"])
        # endTime 加一天与 NestJS +86400000 对齐（覆盖当天整日）
        end = parse_time_string(params["endTime"]) + timedelta(days=1)
        conditions.append(JobLog.create_time.between(begin, end))

    total = (await db.execute(select(func.count()).select_from(JobLog).where(*conditions))).scalar_one()
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    stmt = (
        select(JobLog)
        .where(*conditions)
        .order_by(JobLog.create_time.asc())
        .offset((page_num - 1) * page_size)
        .limit(page_size)
    )
    rows = (await db.execute(stmt)).scalars().all()
    return [_log_to_dict(row) for row in rows], total


# 按 id 数组删除任务日志
async def remove_log(db, ids: list[int]) -> None:
    if not ids:
        return
    await db.execute(delete(JobLog).where(JobLog.job_log_id.in_(ids)))


# 清空任务调度日志（对齐 NestJS cleanJobLog 全表删除）
async def clean_log(db) -> None:
    await db.execute(delete(JobLog))


def export_job_log_xlsx(rows: list[dict]) -> bytes:
    wb = Workbook()
    ws = wb.active
    ws.title = "Sheet1"
    ws.append(["任务名称", "任务组名", "调用目标字符串", "日志信息", "执行状态", "异常信息", "创建时间"])
    for row in rows:
        ws.append([
            row.get("jobName") or "",
            row.get("jobGroup") or "",
            row.get("invokeTarget") or "",
            row.get("jobMessage") or "",
            "成功" if (row.get("status") or "0") == "0" else "失败",
            row.get("exceptionInfo") or "",
            format_biz_time(row["createTime"]) if row.get("createTime") else "",
        ])
    buf = BytesIO()
    wb.save(buf)
    wb.close()
    return buf.getvalue()
