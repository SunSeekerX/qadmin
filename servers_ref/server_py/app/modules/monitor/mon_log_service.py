# 系统监控-日志域服务：操作日志 oper_log + 登录日志 logininfor
# 权威来源 server/src/modules/monitor/log/log.service.ts；表名/列名照 init.sql（oper_log/logininfor）
from datetime import timedelta

from sqlalchemy import delete, func, select

from app.core.redis_keys import AdminKeys
from app.infra.redis import redis
from app.libs import parse_time_string
from app.modules.monitor.entities import Logininfor, OperLog


# 操作日志行转 dict（字段平铺，对齐 NestJS 直接返回实体）
def _oper_to_dict(row: OperLog) -> dict:
    return {
        "operId": row.oper_id,
        "title": row.title,
        "businessType": row.business_type,
        "method": row.method,
        "requestMethod": row.request_method,
        "operatorType": row.operator_type,
        "operName": row.oper_name,
        "deptName": row.dept_name,
        "operUrl": row.oper_url,
        "operIp": row.oper_ip,
        "operLocation": row.oper_location,
        "operParam": row.oper_param,
        "jsonResult": row.json_result,
        "status": row.status,
        "errorMsg": row.error_msg,
        "operTime": row.oper_time,
    }


# 登录日志行转 dict
def _login_to_dict(row: Logininfor) -> dict:
    return {
        "infoId": row.info_id,
        "userName": row.user_name,
        "ipaddr": row.ipaddr,
        "loginLocation": row.login_location,
        "browser": row.browser,
        "os": row.os,
        "status": row.status,
        "msg": row.msg,
        "loginTime": row.login_time,
    }


# 操作日志分页（title/operName 模糊，businessType/status 精确，params 日期范围按 oper_time；默认 operTime DESC）
async def list_oper_log(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(OperLog)
    if query.get("title"):
        stmt = stmt.where(OperLog.title.like(f"%{query['title']}%"))
    if query.get("operName"):
        stmt = stmt.where(OperLog.oper_name.like(f"%{query['operName']}%"))
    if query.get("businessType"):
        stmt = stmt.where(OperLog.business_type == query["businessType"])
    if query.get("status") is not None and query.get("status") != "":
        stmt = stmt.where(OperLog.status == query["status"])
    params = query.get("params")
    if params and params.get("beginTime") and params.get("endTime"):
        begin = parse_time_string(params["beginTime"])
        end = parse_time_string(params["endTime"])
        # 对齐 NestJS endTime + 1 天（覆盖当天整日）
        if end is not None:
            end = end + timedelta(days=1)
        stmt = stmt.where(OperLog.oper_time.between(begin, end))

    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()

    stmt = stmt.order_by(OperLog.oper_time.desc())
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    rows = (await db.execute(stmt.offset(skip).limit(page_size))).scalars().all()
    return [_oper_to_dict(row) for row in rows], total


# 导出操作日志：复用 list_oper_log 筛选条件，不分页取全量（operTime DESC）
async def list_oper_log_for_export(db, query: dict) -> list[dict]:
    stmt = select(OperLog)
    if query.get("title"):
        stmt = stmt.where(OperLog.title.like(f"%{query['title']}%"))
    if query.get("operName"):
        stmt = stmt.where(OperLog.oper_name.like(f"%{query['operName']}%"))
    if query.get("businessType"):
        stmt = stmt.where(OperLog.business_type == query["businessType"])
    if query.get("status") is not None and query.get("status") != "":
        stmt = stmt.where(OperLog.status == query["status"])
    params = query.get("params")
    if params and params.get("beginTime") and params.get("endTime"):
        begin = parse_time_string(params["beginTime"])
        end = parse_time_string(params["endTime"])
        if end is not None:
            end = end + timedelta(days=1)
        stmt = stmt.where(OperLog.oper_time.between(begin, end))
    rows = (await db.execute(stmt.order_by(OperLog.oper_time.desc()))).scalars().all()
    return [_oper_to_dict(row) for row in rows]


# 按 id 数组删除操作日志（WHERE IN 一条 SQL）
async def delete_oper_log(db, ids: list[int]) -> None:
    if not ids:
        return
    await db.execute(delete(OperLog).where(OperLog.oper_id.in_(ids)))


# 清空操作日志
async def clean_oper_log(db) -> None:
    await db.execute(delete(OperLog))


# 登录日志分页（ipaddr/userName 模糊，status 精确，params 日期范围按 login_time）
async def list_login_infor(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(Logininfor)
    if query.get("ipaddr"):
        stmt = stmt.where(Logininfor.ipaddr.like(f"%{query['ipaddr']}%"))
    if query.get("userName"):
        stmt = stmt.where(Logininfor.user_name.like(f"%{query['userName']}%"))
    if query.get("status") is not None and query.get("status") != "":
        stmt = stmt.where(Logininfor.status == query["status"])
    params = query.get("params")
    if params and params.get("beginTime") and params.get("endTime"):
        begin = parse_time_string(params["beginTime"])
        end = parse_time_string(params["endTime"])
        # 对齐 NestJS endTime + 1 天（覆盖当天整日）
        if end is not None:
            end = end + timedelta(days=1)
        stmt = stmt.where(Logininfor.login_time.between(begin, end))

    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()

    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    rows = (await db.execute(stmt.offset(skip).limit(page_size))).scalars().all()
    return [_login_to_dict(row) for row in rows], total


# 导出登录日志：复用 list_login_infor 筛选条件，不分页取全量
async def list_login_infor_for_export(db, query: dict) -> list[dict]:
    stmt = select(Logininfor)
    if query.get("ipaddr"):
        stmt = stmt.where(Logininfor.ipaddr.like(f"%{query['ipaddr']}%"))
    if query.get("userName"):
        stmt = stmt.where(Logininfor.user_name.like(f"%{query['userName']}%"))
    if query.get("status") is not None and query.get("status") != "":
        stmt = stmt.where(Logininfor.status == query["status"])
    params = query.get("params")
    if params and params.get("beginTime") and params.get("endTime"):
        begin = parse_time_string(params["beginTime"])
        end = parse_time_string(params["endTime"])
        if end is not None:
            end = end + timedelta(days=1)
        stmt = stmt.where(Logininfor.login_time.between(begin, end))
    rows = (await db.execute(stmt)).scalars().all()
    return [_login_to_dict(row) for row in rows]


# 按 id 数组删除登录日志
async def delete_login_infor(db, ids: list[int]) -> None:
    if not ids:
        return
    await db.execute(delete(Logininfor).where(Logininfor.info_id.in_(ids)))


# 清空登录日志
async def clean_login_infor(db) -> None:
    await db.execute(delete(Logininfor))


# 解锁用户（清失败计数 admin:login_attempts:*）
# 失败计数按 IP 入库（admin:login_attempts:{ip}），路由传入的是 userName；
# 既删 userName 直接命名的 key，也 scan 全集匹配尾段等于 userName 的 key，禁用 KEYS
async def unlock_user(user_name: str) -> None:
    keys_to_delete: list[str] = [AdminKeys.login_attempts(user_name)]
    pattern = AdminKeys.login_attempts("*")
    async for key in redis.scan_iter(match=pattern, count=100):
        if key.rsplit(":", 1)[-1] == user_name:
            keys_to_delete.append(key)
    if keys_to_delete:
        await redis.delete(*keys_to_delete)
