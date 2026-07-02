# 岗位服务（对齐 NestJS PostService）；隔离表 post 查询/删除加 tenant_clause 过滤
from sqlalchemy import delete, func, insert, select, update

from app.common.tenant_repo import tenant_clause
from app.core import tenant_context
from app.core.response import ApiException
from app.libs import utc_now
from app.modules.system.entities import Post


# 分页查询岗位列表（对齐 list：postCode/postName 模糊，status 精确，按 postSort、createTime 升序）
async def list_post(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(Post)
    count_stmt = select(func.count()).select_from(Post)
    clause = tenant_clause(Post)
    if clause is not None:
        stmt = stmt.where(clause)
        count_stmt = count_stmt.where(clause)
    if query.get("postCode"):
        stmt = stmt.where(Post.post_code.like(f"%{query['postCode']}%"))
        count_stmt = count_stmt.where(Post.post_code.like(f"%{query['postCode']}%"))
    if query.get("postName"):
        stmt = stmt.where(Post.post_name.like(f"%{query['postName']}%"))
        count_stmt = count_stmt.where(Post.post_name.like(f"%{query['postName']}%"))
    if query.get("status"):
        stmt = stmt.where(Post.status == query["status"])
        count_stmt = count_stmt.where(Post.status == query["status"])

    stmt = stmt.order_by(Post.post_sort.asc(), Post.create_time.asc())

    # 分页：pageNum 缺省从头开始；pageSize 缺省取全部（对齐 PaginationPipe take=0 不限制）
    page_num = query.get("pageNum")
    page_size = query.get("pageSize")
    if page_size:
        skip = (page_num - 1) * page_size if page_num else 0
        stmt = stmt.offset(skip).limit(page_size)

    rows = (await db.execute(stmt)).scalars().all()
    total = (await db.execute(count_stmt)).scalar_one()
    return [_to_dict(p) for p in rows], total


# 通过 id 查询岗位（叠加租户过滤，防跨租户）
async def get_by_id(db, post_id: int) -> dict | None:
    stmt = select(Post).where(Post.post_id == post_id)
    clause = tenant_clause(Post)
    if clause is not None:
        stmt = stmt.where(clause)
    post = (await db.execute(stmt)).scalar_one_or_none()
    return _to_dict(post) if post else None


# 通过岗位编码查询（叠加租户过滤）
async def find_by_post_code(db, post_code: str) -> Post | None:
    stmt = select(Post).where(Post.post_code == post_code)
    clause = tenant_clause(Post)
    if clause is not None:
        stmt = stmt.where(clause)
    return (await db.execute(stmt)).scalar_one_or_none()


# 新增岗位（编码唯一校验 + 显式时间 + 当前租户号）
async def create(db, dto: dict, oper: str) -> None:
    if await find_by_post_code(db, dto["postCode"]):
        raise ApiException("岗位编码已存在，请更换")
    now = utc_now()
    await db.execute(insert(Post).values(
        post_code=dto["postCode"], post_name=dto["postName"], post_sort=dto["postSort"],
        status=dto["status"], remark=dto.get("remark") or "",
        tenant_id=tenant_context.get_tenant_id(),
        create_by=oper, update_by=oper, create_time=now, update_time=now,
    ))
    await db.commit()


# 修改岗位（按 id+租户定位，仅改业务字段与 update_time/update_by）
async def update_post(db, dto: dict, oper: str) -> None:
    exist = await get_by_id(db, dto["postId"])
    if not exist:
        raise ApiException("岗位不存在或不属于当前租户")
    stmt = update(Post).where(Post.post_id == dto["postId"])
    clause = tenant_clause(Post)
    if clause is not None:
        stmt = stmt.where(clause)
    await db.execute(stmt.values(
        post_code=dto["postCode"], post_name=dto["postName"], post_sort=dto["postSort"],
        status=dto["status"], remark=dto.get("remark") or "",
        update_by=oper, update_time=utc_now(),
    ))
    await db.commit()


# 批量删除（WHERE post_id IN (...) 一条 SQL，叠加租户过滤防跨租户删）
async def remove(db, ids: list[int]) -> None:
    if not ids:
        return
    stmt = delete(Post).where(Post.post_id.in_(ids))
    clause = tenant_clause(Post)
    if clause is not None:
        stmt = stmt.where(clause)
    await db.execute(stmt)
    await db.commit()


# 实体 -> 平铺 dict（字段 camelCase 对齐前端，对齐 list select 字段集）
def _to_dict(p: Post) -> dict:
    return {
        "postId": p.post_id,
        "postCode": p.post_code,
        "postName": p.post_name,
        "postSort": p.post_sort,
        "status": p.status,
        "remark": p.remark,
        "createBy": p.create_by,
        "createTime": p.create_time,
    }
