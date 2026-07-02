# API 日志服务（对齐 NestJS ApiLogService）
# 访问日志/错误日志均为全局表（无租户隔离），列表按 id DESC，对齐 NestJS order {id:'DESC'}
# 本轮做查询管理接口；写日志拦截器与定时清理 job 留 P5/后置
from datetime import timedelta

from sqlalchemy import delete, func, select

from app.core.response import ApiException
from app.libs import parse_time_string, utc_now
from app.modules.infra.api_log.api_log_entities import ApiAccessLog, ApiErrorLog


# 访问日志行转 dict（字段平铺，对齐 NestJS 直接返回实体）
def _access_to_dict(row: ApiAccessLog) -> dict:
    return {
        "id": row.id,
        "userId": row.user_id,
        "requestMethod": row.request_method,
        "requestUrl": row.request_url,
        "requestParams": row.request_params,
        "userIp": row.user_ip,
        "userAgent": row.user_agent,
        "status": row.status,
        "resultCode": row.result_code,
        "resultMsg": row.result_msg,
        "duration": row.duration,
        "createTime": row.create_time,
    }


# 错误日志行转 dict
def _error_to_dict(row: ApiErrorLog) -> dict:
    return {
        "id": row.id,
        "userId": row.user_id,
        "requestMethod": row.request_method,
        "requestUrl": row.request_url,
        "requestParams": row.request_params,
        "userIp": row.user_ip,
        "userAgent": row.user_agent,
        "exceptionName": row.exception_name,
        "exceptionMessage": row.exception_message,
        "exceptionStackTrace": row.exception_stack_trace,
        "processStatus": row.process_status,
        "createTime": row.create_time,
    }


# 访问日志分页（requestUrl 模糊，userId 精确，params 日期范围按 create_time；默认 id DESC）
async def access_list(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(ApiAccessLog)
    if query.get("requestUrl"):
        stmt = stmt.where(ApiAccessLog.request_url.like(f"%{query['requestUrl']}%"))
    if query.get("userId"):
        stmt = stmt.where(ApiAccessLog.user_id == query["userId"])
    params = query.get("params")
    if params and params.get("beginTime") and params.get("endTime"):
        begin = parse_time_string(params["beginTime"])
        end = parse_time_string(params["endTime"])
        # 对齐 NestJS endTime + 1 天（覆盖当天整日）
        if end is not None:
            end = end + timedelta(days=1)
        stmt = stmt.where(ApiAccessLog.create_time.between(begin, end))

    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()

    stmt = stmt.order_by(ApiAccessLog.id.desc())
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    rows = (await db.execute(stmt.offset(skip).limit(page_size))).scalars().all()
    return [_access_to_dict(row) for row in rows], total


# 错误日志分页（requestUrl 模糊，processStatus 精确；默认 id DESC）
async def error_list(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(ApiErrorLog)
    if query.get("requestUrl"):
        stmt = stmt.where(ApiErrorLog.request_url.like(f"%{query['requestUrl']}%"))
    if query.get("processStatus"):
        stmt = stmt.where(ApiErrorLog.process_status == query["processStatus"])

    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()

    stmt = stmt.order_by(ApiErrorLog.id.desc())
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    rows = (await db.execute(stmt.offset(skip).limit(page_size))).scalars().all()
    return [_error_to_dict(row) for row in rows], total


# 更新错误日志处理状态（1已处理 2已忽略，对齐 NestJS updateErrorProcess）
async def update_error_process(db, error_id: int, process_status: str) -> None:
    row = (await db.execute(select(ApiErrorLog).where(ApiErrorLog.id == error_id))).scalar_one_or_none()
    if not row:
        raise ApiException("错误日志不存在")
    row.process_status = process_status
    await db.flush()


# 清空访问日志（对齐 NestJS cleanAccess，一条 SQL 全表删除）
async def clean_access(db) -> None:
    await db.execute(delete(ApiAccessLog))


# 写访问日志（热路径，调用方 fire-and-forget；拦截器接入留 P5）
async def add_access_log(db, log: dict) -> None:
    row = ApiAccessLog(
        user_id=log.get("userId") or 0,
        request_method=log.get("requestMethod") or "",
        request_url=log.get("requestUrl") or "",
        request_params=log.get("requestParams"),
        user_ip=log.get("userIp") or "",
        user_agent=log.get("userAgent") or "",
        status=log.get("status") or 0,
        result_code=log.get("resultCode") or 0,
        result_msg=log.get("resultMsg") or "",
        duration=log.get("duration") or 0,
        create_time=utc_now(),
    )
    db.add(row)
    await db.flush()


# 写错误日志（热路径，调用方 fire-and-forget；拦截器接入留 P5）
async def add_error_log(db, log: dict) -> None:
    row = ApiErrorLog(
        user_id=log.get("userId") or 0,
        request_method=log.get("requestMethod") or "",
        request_url=log.get("requestUrl") or "",
        request_params=log.get("requestParams"),
        user_ip=log.get("userIp") or "",
        user_agent=log.get("userAgent") or "",
        exception_name=log.get("exceptionName") or "",
        exception_message=log.get("exceptionMessage"),
        exception_stack_trace=log.get("exceptionStackTrace"),
        process_status=log.get("processStatus") or "0",
        create_time=utc_now(),
    )
    db.add(row)
    await db.flush()
