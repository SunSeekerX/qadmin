# 部门服务（对齐 NestJS DeptService）；隔离表 dept 查询/删除/改加 tenant_clause 过滤
# 树用 mpath（materialized-path）：NestJS 靠 TypeORM @Tree 自动维护，这里手动算
#   mpath = 父.mpath + 新id + "."；无父时 mpath = "{新id}."（对齐 init.sql 种子 '1.'）
from sqlalchemy import func, insert, select, text, update

from app.common.tenant_repo import tenant_clause
from app.common.tree import handle_tree
from app.core import tenant_context
from app.core.response import ApiException
from app.libs import utc_now
from app.modules.system.entities import Dept, Role, User, role_depts_dept


# 列表查询（对齐 list：deptName 模糊 / status 精确，delFlag=0，按 orderNum、createTime 升序）
# 返回字段对齐 NestJS getRawMany：parentId = ifnull(parentDeptId,0)
async def list_dept(db, query: dict) -> list[dict]:
    stmt = select(
        Dept.dept_id, Dept.create_time, Dept.dept_name, Dept.order_num, Dept.status, Dept.parent_dept_id
    ).where(Dept.del_flag == "0")
    if query.get("deptName"):
        stmt = stmt.where(Dept.dept_name.like(f"%{query['deptName']}%"))
    if query.get("status"):
        stmt = stmt.where(Dept.status == query["status"])
    clause = tenant_clause(Dept)
    if clause is not None:
        stmt = stmt.where(clause)
    stmt = stmt.order_by(Dept.order_num.asc(), Dept.create_time.asc())
    rows = (await db.execute(stmt)).all()
    return [
        {
            "deptId": r.dept_id,
            "createTime": r.create_time,
            "deptName": r.dept_name,
            "orderNum": r.order_num,
            "status": r.status,
            "parentId": r.parent_dept_id or 0,
        }
        for r in rows
    ]


# 通过 id 查询实体（叠加租户过滤，对齐 findById；供新增/修改父校验与跨模块调用）
async def get_by_id(db, dept_id: int) -> Dept | None:
    stmt = select(Dept).where(Dept.dept_id == dept_id)
    clause = tenant_clause(Dept)
    if clause is not None:
        stmt = stmt.where(clause)
    return (await db.execute(stmt)).scalar_one_or_none()


# 通过 id 查询原始数据（对齐 findRawById，额外含 leader/phone/email）
async def find_raw_by_id(db, dept_id: int) -> dict | None:
    stmt = select(
        Dept.dept_id, Dept.create_time, Dept.dept_name, Dept.order_num, Dept.status,
        Dept.leader, Dept.phone, Dept.email, Dept.parent_dept_id,
    ).where(Dept.del_flag == "0", Dept.dept_id == dept_id)
    clause = tenant_clause(Dept)
    if clause is not None:
        stmt = stmt.where(clause)
    r = (await db.execute(stmt)).first()
    if not r:
        return None
    return {
        "deptId": r.dept_id,
        "createTime": r.create_time,
        "deptName": r.dept_name,
        "orderNum": r.order_num,
        "status": r.status,
        "leader": r.leader,
        "phone": r.phone,
        "email": r.email,
        "parentId": r.parent_dept_id or 0,
    }


# 查询除自己(含子树)外的所有（对齐 outList：concat('.',mpath) not like '%.{deptId}.%'）
async def out_list(db, dept_id: int) -> list[dict]:
    pattern = f"%.{dept_id}.%"
    # 用 func.concat 拼 '.'+mpath 做 not like，避免子树自身被选入
    stmt = select(
        Dept.dept_id, Dept.create_time, Dept.dept_name, Dept.order_num, Dept.status, Dept.parent_dept_id
    ).where(
        Dept.del_flag == "0",
        func.concat(".", Dept.mpath).notlike(pattern),
    )
    clause = tenant_clause(Dept)
    if clause is not None:
        stmt = stmt.where(clause)
    rows = (await db.execute(stmt)).all()
    return [
        {
            "deptId": r.dept_id,
            "createTime": r.create_time,
            "deptName": r.dept_name,
            "orderNum": r.order_num,
            "status": r.status,
            "parentId": r.parent_dept_id or 0,
        }
        for r in rows
    ]


# 通过 parentId 查询其所有孩子（对齐 findChildsByParentId，删除前校验用）
async def find_childs_by_parent_id(db, parent_id: int) -> list[Dept]:
    stmt = select(Dept).where(Dept.del_flag == "0", Dept.parent_dept_id == parent_id)
    clause = tenant_clause(Dept)
    if clause is not None:
        stmt = stmt.where(clause)
    return list((await db.execute(stmt)).scalars().all())


# 部门树（对齐 treeselect/treeselectByOrg：deptId as id / deptName as label / parentDeptId as parentId）
# data_scope_sql 非空时按数据范围过滤：innerJoin 创建人(dept.createBy=user.userName) + 片段(dept/user 别名)
async def treeselect(db, data_scope_sql: str = "") -> list[dict]:
    stmt = select(Dept.dept_id, Dept.dept_name, Dept.parent_dept_id).where(Dept.del_flag == "0")
    clause = tenant_clause(Dept)
    if clause is not None:
        stmt = stmt.where(clause)
    if data_scope_sql:
        stmt = stmt.join(User, Dept.create_by == User.user_name).where(text(data_scope_sql))
    rows = (await db.execute(stmt)).all()
    nodes = [{"id": r.dept_id, "label": r.dept_name, "parentId": r.parent_dept_id} for r in rows]
    return handle_tree(nodes, id_key="id")


# 角色已勾选的部门 id 列表（对齐 getCheckedKeys：innerJoin dept.roles 并过滤 role.delFlag=0；供 role 模块 deptTree 复用）
async def get_checked_keys(db, role_id: int) -> list[int]:
    stmt = (
        select(Dept.dept_id)
        .join(role_depts_dept, Dept.dept_id == role_depts_dept.c.dept_id)
        .join(Role, role_depts_dept.c.role_id == Role.role_id)
        .where(Role.role_id == role_id, Dept.del_flag == "0", Role.del_flag == "0")
    )
    clause = tenant_clause(Dept)
    if clause is not None:
        stmt = stmt.where(clause)
    rows = (await db.execute(stmt)).all()
    return [r.dept_id for r in rows]


# 新增或修改（对齐 addOrUpdate：有 deptId 则改、否则增；新增手动算 mpath）
async def add_or_update(db, dto: dict, oper: str) -> None:
    parent_id = dto.get("parentId")
    parent = None
    if parent_id:
        parent = await get_by_id(db, parent_id)

    dept_id = dto.get("deptId")
    if dept_id:
        await _update(db, dto, parent, oper)
    else:
        await _create(db, dto, parent, oper)
    await db.commit()


# 新增：先 INSERT 拿自增 id，再回填 mpath（父.mpath + 新id + "."；无父时 "{新id}."）
async def _create(db, dto: dict, parent: Dept | None, oper: str) -> None:
    now = utc_now()
    result = await db.execute(insert(Dept).values(
        dept_name=dto["deptName"],
        order_num=dto.get("orderNum") or 0,
        leader=dto.get("leader"),
        phone=dto.get("phone"),
        email=dto.get("email"),
        status=dto.get("status") or "0",
        del_flag="0",
        parent_dept_id=parent.dept_id if parent else None,
        mpath="",
        tenant_id=tenant_context.get_tenant_id(),
        create_by=oper, update_by=oper, create_time=now, update_time=now,
    ))
    new_id = result.inserted_primary_key[0]
    parent_path = parent.mpath if parent and parent.mpath else ""
    mpath = f"{parent_path}{new_id}."
    await db.execute(update(Dept).where(Dept.dept_id == new_id).values(mpath=mpath))


# 修改：按 id+租户定位，改业务字段；父变更时同步 parentDeptId 与 mpath
async def _update(db, dto: dict, parent: Dept | None, oper: str) -> None:
    dept_id = dto["deptId"]
    exist = await get_by_id(db, dept_id)
    if not exist:
        raise ApiException("部门不存在或不属于当前租户")
    parent_path = parent.mpath if parent and parent.mpath else ""
    mpath = f"{parent_path}{dept_id}."
    stmt = update(Dept).where(Dept.dept_id == dept_id)
    clause = tenant_clause(Dept)
    if clause is not None:
        stmt = stmt.where(clause)
    await db.execute(stmt.values(
        dept_name=dto["deptName"],
        order_num=dto.get("orderNum") or 0,
        leader=dto.get("leader"),
        phone=dto.get("phone"),
        email=dto.get("email"),
        status=dto.get("status") or "0",
        parent_dept_id=parent.dept_id if parent else None,
        mpath=mpath,
        update_by=oper, update_time=utc_now(),
    ))


# 逻辑删除（对齐 delete：del_flag='2'，叠加租户过滤）
async def remove(db, dept_id: int, oper: str) -> None:
    stmt = update(Dept).where(Dept.dept_id == dept_id)
    clause = tenant_clause(Dept)
    if clause is not None:
        stmt = stmt.where(clause)
    await db.execute(stmt.values(del_flag="2", update_by=oper, update_time=utc_now()))
    await db.commit()
