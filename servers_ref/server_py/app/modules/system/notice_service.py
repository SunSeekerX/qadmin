# 通知公告服务（对齐 NestJS NoticeService）：租户隔离表，查询/删除叠加 tenant_clause
from sqlalchemy import delete as sa_delete, func, insert, select, update as sa_update

from app.common.tenant_repo import tenant_clause
from app.core import tenant_context
from app.core.response import ApiException
from app.libs import utc_now
from app.modules.system.notice_entities import Notice


# 分页查询（对齐 list：select 部分列，title/createBy 模糊，noticeType 精确）
async def list_notice(db, query: dict) -> tuple[list[dict], int]:
    cols = (
        Notice.notice_id, Notice.notice_title, Notice.create_by,
        Notice.create_time, Notice.notice_type, Notice.status,
    )
    conds = []
    clause = tenant_clause(Notice)
    if clause is not None:
        conds.append(clause)
    if query.get("noticeTitle"):
        conds.append(Notice.notice_title.like(f"%{query['noticeTitle']}%"))
    if query.get("createBy"):
        conds.append(Notice.create_by.like(f"%{query['createBy']}%"))
    if query.get("noticeType"):
        conds.append(Notice.notice_type == query["noticeType"])

    # 分页参数（对齐 PaginationPipe：skip = pageNum ? (pageNum-1)*pageSize : 0，take = pageSize ?? 0）
    # pageSize 缺省 take=0，TypeORM 不应用 LIMIT 返回全部；这里同样缺省不 limit（与 post 模块一致）
    page_num = query.get("pageNum")
    page_size = query.get("pageSize")

    total_stmt = select(func.count()).select_from(Notice)
    list_stmt = select(*cols)
    for cond in conds:
        total_stmt = total_stmt.where(cond)
        list_stmt = list_stmt.where(cond)
    if page_size:
        skip = (page_num - 1) * page_size if page_num else 0
        list_stmt = list_stmt.offset(skip).limit(page_size)

    total = (await db.execute(total_stmt)).scalar_one()
    rows = (await db.execute(list_stmt)).all()
    result = [
        {
            "noticeId": r.notice_id,
            "noticeTitle": r.notice_title,
            "createBy": r.create_by,
            "createTime": r.create_time,
            "noticeType": r.notice_type,
            "status": r.status,
        }
        for r in rows
    ]
    return result, total


# 按 id 查询完整行（对齐 findById，叠加租户过滤）
async def get_by_id(db, notice_id: int) -> dict | None:
    stmt = select(Notice).where(Notice.notice_id == notice_id)
    clause = tenant_clause(Notice)
    if clause is not None:
        stmt = stmt.where(clause)
    notice = (await db.execute(stmt)).scalar_one_or_none()
    if not notice:
        return None
    return {
        "noticeId": notice.notice_id,
        "noticeTitle": notice.notice_title,
        "noticeType": notice.notice_type,
        "noticeContent": notice.notice_content,
        "status": notice.status,
        "createBy": notice.create_by,
        "updateBy": notice.update_by,
        "remark": notice.remark,
        "tenantId": notice.tenant_id,
        "createTime": notice.create_time,
        "updateTime": notice.update_time,
    }


# 新增（对齐 addOrUpdate 新增分支：租户号取当前上下文，时间显式控制）
async def create(db, dto: dict, oper: str) -> None:
    now = utc_now()
    values = {
        "notice_title": dto["noticeTitle"],
        "notice_type": dto["noticeType"],
        "notice_content": dto.get("noticeContent"),
        "status": dto.get("status") or "0",
        "tenant_id": tenant_context.get_required_tenant_id(),
        "create_by": oper,
        "update_by": oper,
        "create_time": now,
        "update_time": now,
    }
    await db.execute(insert(Notice).values(**values))


# 更新（对齐 addOrUpdate 编辑分支：先校验存在且属当前租户，不改 tenantId）
async def update(db, dto: dict, oper: str) -> None:
    exist = await get_by_id(db, dto["noticeId"])
    if not exist:
        raise ApiException("公告不存在或不属于当前租户")
    stmt = sa_update(Notice).where(Notice.notice_id == dto["noticeId"])
    clause = tenant_clause(Notice)
    if clause is not None:
        stmt = stmt.where(clause)
    stmt = stmt.values(
        notice_title=dto["noticeTitle"],
        notice_type=dto["noticeType"],
        notice_content=dto.get("noticeContent"),
        status=dto.get("status") or "0",
        update_by=oper,
        update_time=utc_now(),
    )
    await db.execute(stmt)


# 删除（对齐 delete：WHERE id IN + 租户过滤防跨租户删，一条 SQL）
async def remove(db, ids: list[int]) -> None:
    stmt = sa_delete(Notice).where(Notice.notice_id.in_(ids))
    clause = tenant_clause(Notice)
    if clause is not None:
        stmt = stmt.where(clause)
    await db.execute(stmt)
