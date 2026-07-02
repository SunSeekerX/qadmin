# isay 随言服务（对齐 NestJS IsayService）；biz_isay 为全局表无租户隔离
# 表间关联全部由程序代码完成，不建外键
from sqlalchemy import delete, func, select

from app.libs import utc_now

from app.biz.isay.isay_entities import BizIsay


# 行转 dict（字段平铺，对齐 NestJS 直接返回实体）
def _to_dict(row: BizIsay) -> dict:
    return {
        "id": row.id,
        "content": row.content,
        "status": row.status,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 公开列表行转 dict（只含 id/content/createTime，对齐 publicList select）
def _public_to_dict(row: BizIsay) -> dict:
    return {"id": row.id, "content": row.content, "createTime": row.create_time}


# 取分页 skip/take（对齐 PaginationPipe：pageNum 存在时 (pageNum-1)*pageSize，否则 0；take 为 pageSize ?? 0）
def _skip_take(page_num: int | None, page_size: int | None) -> tuple[int, int]:
    take = page_size if page_size is not None else 0
    skip = (page_num - 1) * page_size if page_num else 0
    return skip, take


# 新增随言（时间显式控制，createBy/updateBy 由路由传入；对齐 add insert）
async def add(db, dto: dict, oper_name: str) -> dict:
    now = utc_now()
    row = BizIsay(
        content=dto["content"],
        status=dto.get("status") or "0",
        create_by=oper_name,
        update_by=oper_name,
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.flush()
    return _to_dict(row)


# 更新随言（只改 content/status/updateBy，update_time 显式控制；对齐 update）
async def update(db, dto: dict, oper_name: str) -> dict:
    values = {"update_by": oper_name, "update_time": utc_now()}
    if dto.get("content") is not None:
        values["content"] = dto["content"]
    if dto.get("status") is not None:
        values["status"] = dto["status"]
    row = (await db.execute(select(BizIsay).where(BizIsay.id == dto["id"]))).scalar_one_or_none()
    if row is not None:
        for key, value in values.items():
            setattr(row, key, value)
        await db.flush()
    return {"success": True}


# 后台分页列表（status/keyword 过滤，createTime DESC；对齐 list）
async def list_isay(db, status: str | None, keyword: str | None, page_num: int | None, page_size: int | None) -> tuple[list[dict], int]:
    skip, take = _skip_take(page_num, page_size)
    base = select(BizIsay)
    if status:
        base = base.where(BizIsay.status == status)
    if keyword:
        base = base.where(BizIsay.content.like(f"%{keyword}%"))
    total = (await db.execute(select(func.count()).select_from(base.subquery()))).scalar_one()
    stmt = base.order_by(BizIsay.create_time.desc()).offset(skip).limit(take)
    rows = (await db.execute(stmt)).scalars().all()
    return [_to_dict(row) for row in rows], total


# 公开列表（status 强制 0，keyword 过滤，createTime DESC，只返回 id/content/createTime；对齐 publicList）
async def public_list(db, keyword: str | None, page_num: int | None, page_size: int | None) -> tuple[list[dict], int]:
    skip, take = _skip_take(page_num, page_size)
    base = select(BizIsay).where(BizIsay.status == "0")
    if keyword:
        base = base.where(BizIsay.content.like(f"%{keyword}%"))
    total = (await db.execute(select(func.count()).select_from(base.subquery()))).scalar_one()
    stmt = base.order_by(BizIsay.create_time.desc()).offset(skip).limit(take)
    rows = (await db.execute(stmt)).scalars().all()
    return [_public_to_dict(row) for row in rows], total


# 详情（不存在返回 None，对齐 findById findOneBy）
async def find_by_id(db, isay_id: int) -> dict | None:
    row = (await db.execute(select(BizIsay).where(BizIsay.id == isay_id))).scalar_one_or_none()
    return _to_dict(row) if row is not None else None


# 批量删除（WHERE id IN (...) 一条 SQL；对齐 delete）
async def delete_isay(db, ids: list[int]) -> dict:
    if not ids:
        return {"success": True}
    await db.execute(delete(BizIsay).where(BizIsay.id.in_(ids)))
    return {"success": True}
