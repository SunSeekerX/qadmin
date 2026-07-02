# 角色服务（对齐 NestJS RoleService）
# 隔离表 role 查询/删除/改加 tenant_clause 过滤
# 多对多用关联表 role_menus_menu / role_depts_dept / user_roles_role 手动 join/insert/delete（不建外键关系）
from datetime import timedelta

from sqlalchemy import delete, func, insert, select, update

from app.common.tenant_repo import tenant_clause
from app.common.tree import handle_tree
from app.core import tenant_context
from app.core.redis_keys import clear_user_session_cache_batch
from app.core.response import ApiException
from app.libs import parse_time_string, utc_now
from app.modules.system.entities import (
    Dept,
    Role,
    User,
    role_depts_dept,
    role_menus_menu,
    user_roles_role,
)

# 超级管理员角色固定 role_id=1 / role_key='admin'，是权限锚点（getInfo 特判为 *:*:*），受保护
SUPER_ADMIN_ROLE_ID = 1


# 超级管理员角色受保护，禁止修改/删除/改数据范围/改状态/改成员（对齐 assertNotSuperAdminRole）
def _assert_not_super_admin_role(role: Role) -> None:
    if role and (role.role_key == "admin" or role.role_id == SUPER_ADMIN_ROLE_ID):
        raise ApiException("超级管理员角色受保护，不允许修改或删除")


# 按 role_id 读出后做超管角色校验（cancel/select_all 用，忽略租户探测，对齐 assertNotSuperAdminRoleId）
async def _assert_not_super_admin_role_id(db, role_id: int) -> None:
    with tenant_context.ignore():
        role = (await db.execute(select(Role).where(Role.role_id == role_id))).scalar_one_or_none()
    if role:
        _assert_not_super_admin_role(role)


# 查这些角色下的所有用户 id（角色/数据权限/成员变更后失效其登录态用，对齐 findUserIdsByRoleIds）
async def _find_user_ids_by_role_ids(db, role_ids: list[int]) -> list[int]:
    if not role_ids:
        return []
    rows = (await db.execute(
        select(user_roles_role.c.user_id).where(user_roles_role.c.role_id.in_(role_ids)).distinct()
    )).scalars().all()
    return [int(uid) for uid in rows]


# 角色行 -> 平铺 dict（字段 camelCase 对齐前端，对齐 list select 字段集）
def _to_dict(row: Role) -> dict:
    return {
        "roleId": row.role_id,
        "roleName": row.role_name,
        "roleKey": row.role_key,
        "roleSort": row.role_sort,
        "dataScope": row.data_scope,
        "menuCheckStrictly": bool(row.menu_check_strictly),
        "deptCheckStrictly": bool(row.dept_check_strictly),
        "status": row.status,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "remark": row.remark,
    }


# 分页查询（roleName/roleKey 模糊，status 精确，params 日期范围按 create_time；按 roleSort、createTime 升序）
async def list_role(db, query: dict) -> tuple[list[dict], int]:
    conditions = [Role.del_flag == "0"]
    clause = tenant_clause(Role)
    if clause is not None:
        conditions.append(clause)
    if query.get("roleName"):
        conditions.append(Role.role_name.like(f"%{query['roleName']}%"))
    if query.get("roleKey"):
        conditions.append(Role.role_key.like(f"%{query['roleKey']}%"))
    if query.get("status"):
        conditions.append(Role.status == query["status"])
    params = query.get("params")
    if params and params.get("beginTime") and params.get("endTime"):
        begin = parse_time_string(params["beginTime"])
        # endTime 加一天与 NestJS moment().add(1,'day') 对齐
        end = parse_time_string(params["endTime"]) + timedelta(days=1)
        conditions.append(Role.create_time.between(begin, end))

    total = (await db.execute(select(func.count()).select_from(Role).where(*conditions))).scalar_one()
    stmt = select(Role).where(*conditions).order_by(Role.role_sort.asc(), Role.create_time.asc())
    page_num = query.get("pageNum")
    page_size = query.get("pageSize")
    if page_size:
        skip = (page_num - 1) * page_size if page_num else 0
        stmt = stmt.offset(skip).limit(page_size)
    rows = (await db.execute(stmt)).scalars().all()
    return [_to_dict(row) for row in rows], total


# 通过 id 查询角色（叠加租户过滤，del_flag 不限以对齐 NestJS findById 仅按 roleId+租户）
async def get_by_id(db, role_id: int) -> dict | None:
    stmt = select(Role).where(Role.role_id == role_id)
    clause = tenant_clause(Role)
    if clause is not None:
        stmt = stmt.where(clause)
    row = (await db.execute(stmt)).scalar_one_or_none()
    return _to_dict(row) if row else None


# 通过 id 取角色实体（内部用，叠加租户过滤）
async def _find_entity_by_id(db, role_id: int) -> Role | None:
    stmt = select(Role).where(Role.role_id == role_id)
    clause = tenant_clause(Role)
    if clause is not None:
        stmt = stmt.where(clause)
    return (await db.execute(stmt)).scalar_one_or_none()


# 通过 id 数组查询（del_flag=0，叠加租户过滤）——供 user 模块调用
async def list_by_ids(db, ids: list[int]) -> list[dict]:
    if not ids:
        return []
    stmt = select(Role).where(Role.role_id.in_(ids), Role.del_flag == "0")
    clause = tenant_clause(Role)
    if clause is not None:
        stmt = stmt.where(clause)
    rows = (await db.execute(stmt)).scalars().all()
    return [_to_dict(row) for row in rows]


# 新增或编辑角色（含菜单关联 role_menus_menu 重建，对齐 addOrUpdate）
async def create(db, dto: dict, oper: str) -> None:
    await _assert_menus_in_tenant_package(db, dto.get("menuIds") or [])
    role_id = dto.get("roleId")
    now = utc_now()
    if role_id:
        # 编辑：校验角色属于当前租户
        exist = await _find_entity_by_id(db, role_id)
        if not exist:
            raise ApiException("角色不存在或不属于当前租户")
        _assert_not_super_admin_role(exist)
        # 校验 roleKey 在当前租户内唯一（排除自身、仅比未删除行），防把当前角色改成与他人相同的权限字符（对齐 NestJS 更新分支）
        dup_stmt = select(Role.role_id).where(Role.role_key == dto["roleKey"], Role.del_flag == "0", Role.role_id != role_id)
        dup_clause = tenant_clause(Role)
        if dup_clause is not None:
            dup_stmt = dup_stmt.where(dup_clause)
        if (await db.execute(dup_stmt)).first():
            raise ApiException("角色权限字符已存在，请更换")
        stmt = update(Role).where(Role.role_id == role_id)
        clause = tenant_clause(Role)
        if clause is not None:
            stmt = stmt.where(clause)
        await db.execute(stmt.values(
            role_name=dto["roleName"],
            role_key=dto["roleKey"],
            role_sort=dto["roleSort"],
            status=dto["status"],
            data_scope=dto.get("dataScope") or exist.data_scope,
            menu_check_strictly=1 if (dto.get("menuCheckStrictly") if dto.get("menuCheckStrictly") is not None else True) else 0,
            dept_check_strictly=1 if (dto.get("deptCheckStrictly") if dto.get("deptCheckStrictly") is not None else True) else 0,
            remark=dto.get("remark") or "",
            update_by=oper,
            update_time=now,
        ))
        # 菜单关联重建
        await db.execute(delete(role_menus_menu).where(role_menus_menu.c.role_id == role_id))
        await _insert_role_menus(db, role_id, dto.get("menuIds") or [])
    else:
        # 新增：校验 roleKey 在当前租户内唯一（仅比对未删除行，防重复权限字符导致权限判定歧义），对齐 NestJS
        dup_stmt = select(Role.role_id).where(Role.role_key == dto["roleKey"], Role.del_flag == "0")
        dup_clause = tenant_clause(Role)
        if dup_clause is not None:
            dup_stmt = dup_stmt.where(dup_clause)
        if (await db.execute(dup_stmt)).first():
            raise ApiException("角色权限字符已存在，请更换")
        # 新增：明文 dto 非实体实例，手动设当前租户号
        result = await db.execute(insert(Role).values(
            role_name=dto["roleName"],
            role_key=dto["roleKey"],
            role_sort=dto["roleSort"],
            status=dto["status"],
            data_scope=dto.get("dataScope") or "1",
            menu_check_strictly=1 if (dto.get("menuCheckStrictly") if dto.get("menuCheckStrictly") is not None else True) else 0,
            dept_check_strictly=1 if (dto.get("deptCheckStrictly") if dto.get("deptCheckStrictly") is not None else True) else 0,
            del_flag="0",
            remark=dto.get("remark") or "",
            tenant_id=tenant_context.get_required_tenant_id(),
            create_by=oper, update_by=oper, create_time=now, update_time=now,
        ))
        new_role_id = result.inserted_primary_key[0]
        await _insert_role_menus(db, new_role_id, dto.get("menuIds") or [])
    await db.commit()
    # 编辑角色(菜单/名称等变更)后失效该角色下用户登录态；新增角色无关联用户（对齐 NestJS clearUserSessionCacheBatch）
    if role_id:
        await clear_user_session_cache_batch(await _find_user_ids_by_role_ids(db, [role_id]))


# 批量写入角色-菜单关联（一条 INSERT，避免循环逐条）
async def _insert_role_menus(db, role_id: int, menu_ids: list[int]) -> None:
    if not menu_ids:
        return
    await db.execute(insert(role_menus_menu).values(
        [{"role_id": role_id, "menu_id": menu_id} for menu_id in menu_ids]
    ))


# 逻辑删除角色（del_flag=2，叠加租户过滤，清空菜单/部门关联，对齐 delete）
async def remove(db, ids: list[int], oper: str) -> None:
    if not ids:
        return
    # 超管角色不允许删除（逐个校验，含 role_id=1 / role_key='admin'）
    targets = (await db.execute(select(Role).where(Role.role_id.in_(ids)))).scalars().all()
    for role in targets:
        _assert_not_super_admin_role(role)
    # 删除前先取受影响用户 id（关联表删除后 join 不到）
    affected_user_ids = await _find_user_ids_by_role_ids(db, list(ids))
    stmt = update(Role).where(Role.role_id.in_(ids)).values(del_flag="2", update_by=oper, update_time=utc_now())
    clause = tenant_clause(Role)
    if clause is not None:
        stmt = stmt.where(clause)
    await db.execute(stmt)
    # 清关联：菜单、部门
    await db.execute(delete(role_menus_menu).where(role_menus_menu.c.role_id.in_(ids)))
    await db.execute(delete(role_depts_dept).where(role_depts_dept.c.role_id.in_(ids)))
    await db.commit()
    # 角色删除后失效其下用户登录态（对齐 NestJS clearUserSessionCacheBatch）
    await clear_user_session_cache_batch(affected_user_ids)


# 更改角色状态（叠加租户过滤，对齐 changeStatus）
async def change_status(db, role_id: int, status: str, oper: str) -> None:
    exist = await _find_entity_by_id(db, role_id)
    if not exist:
        raise ApiException("角色不存在或不属于当前租户")
    _assert_not_super_admin_role(exist)
    stmt = update(Role).where(Role.role_id == role_id).values(status=status, update_by=oper, update_time=utc_now())
    clause = tenant_clause(Role)
    if clause is not None:
        stmt = stmt.where(clause)
    await db.execute(stmt)
    await db.commit()
    # 角色状态变更后失效其下用户登录态（对齐 NestJS clearUserSessionCacheBatch）
    await clear_user_session_cache_batch(await _find_user_ids_by_role_ids(db, [role_id]))


# 更新数据权限（改 data_scope + 自定义部门 role_depts_dept 重建，对齐 updateDataScope）
async def update_data_scope(db, dto: dict, oper: str) -> None:
    role_id = dto["roleId"]
    exist = await _find_entity_by_id(db, role_id)
    if not exist:
        raise ApiException("角色不存在或不属于当前租户")
    _assert_not_super_admin_role(exist)
    dept_ids = dto.get("deptIds") or []
    # 校验传入部门都属于当前租户（含外租户部门则拒绝）
    if dept_ids:
        owned = await _list_owned_dept_ids(db, dept_ids)
        if len(owned) != len(set(dept_ids)):
            raise ApiException("存在不属于当前租户的部门，操作被拒绝")
    # 父子联动取消时排除所有父级（只取最后一级），否则取全部
    if dto.get("deptCheckStrictly"):
        final_dept_ids = await _list_leaf_dept_ids(db, dept_ids)
    else:
        final_dept_ids = list(dict.fromkeys(dept_ids))

    stmt = update(Role).where(Role.role_id == role_id).values(
        data_scope=dto.get("dataScope") or exist.data_scope,
        dept_check_strictly=1 if (dto.get("deptCheckStrictly") if dto.get("deptCheckStrictly") is not None else True) else 0,
        update_by=oper, update_time=utc_now(),
    )
    clause = tenant_clause(Role)
    if clause is not None:
        stmt = stmt.where(clause)
    await db.execute(stmt)
    # 部门关联重建
    await db.execute(delete(role_depts_dept).where(role_depts_dept.c.role_id == role_id))
    if final_dept_ids:
        await db.execute(insert(role_depts_dept).values(
            [{"role_id": role_id, "dept_id": dept_id} for dept_id in final_dept_ids]
        ))
    await db.commit()
    # 数据权限变更后失效其下用户登录态（对齐 NestJS clearUserSessionCacheBatch）
    await clear_user_session_cache_batch(await _find_user_ids_by_role_ids(db, [role_id]))


# 取属于当前租户且未删除的部门 id（对齐 deptService.listByIdArr 的归属校验）
async def _list_owned_dept_ids(db, dept_ids: list[int]) -> list[int]:
    if not dept_ids:
        return []
    stmt = select(Dept.dept_id).where(Dept.dept_id.in_(dept_ids), Dept.del_flag == "0")
    clause = tenant_clause(Dept)
    if clause is not None:
        stmt = stmt.where(clause)
    return list((await db.execute(stmt)).scalars().all())


# 取最后一级部门 id（排除作为他人祖先的父级，对齐 deptService.listByIdArrFilter 的 not exists 子查询）
async def _list_leaf_dept_ids(db, dept_ids: list[int]) -> list[int]:
    if not dept_ids:
        return []
    # 取候选部门的 mpath，程序侧判定：若某 dept 的 dept_id 出现在其他候选 dept 的 mpath 中则为父级，排除
    stmt = select(Dept.dept_id, Dept.mpath).where(Dept.dept_id.in_(dept_ids), Dept.del_flag == "0")
    clause = tenant_clause(Dept)
    if clause is not None:
        stmt = stmt.where(clause)
    rows = (await db.execute(stmt)).all()
    # 收集所有候选部门 mpath 段集合（mpath 形如 "1.2.3."）
    ancestor_ids: set[int] = set()
    for row in rows:
        segments = [s for s in (row.mpath or "").split(".") if s]
        for seg in segments:
            ancestor_ids.add(int(seg))
    leaf_ids: list[int] = []
    for row in rows:
        # 自身 id 出现在别的候选部门 mpath 里 -> 是父级，排除
        is_ancestor_of_other = False
        for other in rows:
            if other.dept_id == row.dept_id:
                continue
            other_segments = {int(s) for s in (other.mpath or "").split(".") if s}
            if row.dept_id in other_segments:
                is_ancestor_of_other = True
                break
        if not is_ancestor_of_other:
            leaf_ids.append(row.dept_id)
    return leaf_ids


# ========== 角色-部门数据权限树（对齐 dept.controller roleDeptTreeselect）==========

# 部门树（{id,label,parentId}，del_flag=0，叠加租户过滤，handle_tree 构树）
async def dept_treeselect(db) -> list[dict]:
    stmt = select(Dept.dept_id, Dept.dept_name, Dept.parent_dept_id).where(Dept.del_flag == "0")
    clause = tenant_clause(Dept)
    if clause is not None:
        stmt = stmt.where(clause)
    rows = (await db.execute(stmt)).all()
    dept_arr = [{"id": r.dept_id, "label": r.dept_name, "parentId": r.parent_dept_id} for r in rows]
    return handle_tree(dept_arr, id_key="id")


# 取角色已勾选的部门 id 数组（join role_depts_dept，del_flag=0，叠加租户过滤）
async def get_dept_checked_keys(db, role_id: int) -> list[int]:
    stmt = (
        select(Dept.dept_id)
        .join(role_depts_dept, Dept.dept_id == role_depts_dept.c.dept_id)
        .where(role_depts_dept.c.role_id == role_id, Dept.del_flag == "0")
    )
    clause = tenant_clause(Dept)
    if clause is not None:
        stmt = stmt.where(clause)
    return list((await db.execute(stmt)).scalars().all())


# ========== 角色分配用户（对齐 userService.list(dto, roleId, reverse)）==========

# 用户行 -> 平铺 dict（对齐 user 列表展示字段）
def _user_to_dict(row: User) -> dict:
    return {
        "userId": row.user_id,
        "userName": row.user_name,
        "nickName": row.nick_name,
        "email": row.email,
        "phonenumber": row.phonenumber,
        "status": row.status,
        "createTime": row.create_time,
        "remark": row.remark,
        "deptId": row.dept_id,
    }


# 分页查询角色下已分配/未分配的用户列表（reverse=True 取未分配）
async def allocated_list(db, query: dict, role_id: int, reverse: bool = False) -> tuple[list[dict], int]:
    conditions = [User.del_flag == "0"]
    clause = tenant_clause(User)
    if clause is not None:
        conditions.append(clause)
    if query.get("userName"):
        conditions.append(User.user_name.like(f"%{query['userName']}%"))
    if query.get("phonenumber"):
        conditions.append(User.phonenumber.like(f"%{query['phonenumber']}%"))

    if reverse:
        # 未分配：user_id 不在该角色的 user_roles_role 子集中
        sub = select(user_roles_role.c.user_id).where(user_roles_role.c.role_id == role_id)
        conditions.append(User.user_id.notin_(sub))
        base = select(User).where(*conditions)
        count_base = select(func.count()).select_from(User).where(*conditions)
    else:
        # 已分配：join user_roles_role + role(del_flag=0)
        conditions.append(user_roles_role.c.role_id == role_id)
        conditions.append(Role.del_flag == "0")
        base = (
            select(User)
            .join(user_roles_role, User.user_id == user_roles_role.c.user_id)
            .join(Role, Role.role_id == user_roles_role.c.role_id)
            .where(*conditions)
        )
        count_base = (
            select(func.count())
            .select_from(User)
            .join(user_roles_role, User.user_id == user_roles_role.c.user_id)
            .join(Role, Role.role_id == user_roles_role.c.role_id)
            .where(*conditions)
        )

    total = (await db.execute(count_base)).scalar_one()
    stmt = base.order_by(User.create_time.asc())
    page_num = query.get("pageNum")
    page_size = query.get("pageSize")
    if page_size:
        skip = (page_num - 1) * page_size if page_num else 0
        stmt = stmt.offset(skip).limit(page_size)
    rows = (await db.execute(stmt)).scalars().all()
    return [_user_to_dict(row) for row in rows], total


# 取消角色下的用户（删除 user_roles_role，含同租户校验，对齐 cancel）
async def cancel(db, role_id: int, user_ids: list[int]) -> None:
    await _assert_role_and_users_same_tenant(db, role_id, user_ids)
    await _assert_not_super_admin_role_id(db, role_id)
    if not user_ids:
        return
    await db.execute(delete(user_roles_role).where(
        user_roles_role.c.role_id == role_id,
        user_roles_role.c.user_id.in_(user_ids),
    ))
    await db.commit()
    # 角色成员变更后失效相关用户登录态（对齐 NestJS clearUserSessionCacheBatch）
    await clear_user_session_cache_batch([int(uid) for uid in user_ids])


# 给角色添加用户（插入 user_roles_role，含同租户校验 + 去重，对齐 selectAll）
async def select_all(db, role_id: int, user_ids: list[int]) -> None:
    await _assert_role_and_users_same_tenant(db, role_id, user_ids)
    await _assert_not_super_admin_role_id(db, role_id)
    if not user_ids:
        return
    # 已存在的关联，避免重复插入触发主键冲突
    existing = set((await db.execute(
        select(user_roles_role.c.user_id).where(
            user_roles_role.c.role_id == role_id,
            user_roles_role.c.user_id.in_(user_ids),
        )
    )).scalars().all())
    to_insert = [uid for uid in user_ids if uid not in existing]
    if to_insert:
        await db.execute(insert(user_roles_role).values(
            [{"user_id": uid, "role_id": role_id} for uid in to_insert]
        ))
    await db.commit()
    # 角色成员变更后失效相关用户登录态（对齐 NestJS clearUserSessionCacheBatch）
    await clear_user_session_cache_batch([int(uid) for uid in user_ids])


# 同租户校验：角色与待绑定用户必须都属于当前租户（裸关联写入无 SELECT 可依赖，显式校验，对齐 assertRoleAndUsersSameTenant）
async def _assert_role_and_users_same_tenant(db, role_id: int, user_ids: list[int]) -> None:
    if tenant_context.is_ignore():
        return
    tenant_id = tenant_context.get_tenant_id()
    if tenant_id is None:
        return
    # 故意跨租户探测角色归属：忽略过滤读出后显式比对
    with tenant_context.ignore():
        role = (await db.execute(select(Role.role_id, Role.tenant_id).where(Role.role_id == role_id))).first()
    if not role or role.tenant_id != tenant_id:
        raise ApiException("角色不存在或不属于当前租户")
    if not user_ids:
        return
    count = (await db.execute(
        select(func.count()).select_from(User).where(User.user_id.in_(user_ids), User.tenant_id == tenant_id)
    )).scalar_one()
    if count != len(set(user_ids)):
        raise ApiException("存在不属于当前租户的用户，操作被拒绝")


# 非系统租户建/改角色时，所选菜单必须是本租户套餐菜单子集，防越套餐提权（对齐 assertMenusInTenantPackage）
async def _assert_menus_in_tenant_package(db, menu_ids: list[int]) -> None:
    if tenant_context.is_ignore() or not tenant_context.is_enabled():
        return
    tenant_id = tenant_context.get_tenant_id()
    if tenant_id is None or tenant_id == 0:
        return
    # 懒导入避免与 tenant_service 形成 import 环
    from app.modules.system import tenant_service

    allowed = await tenant_service.get_tenant_allowed_menu_ids(db, tenant_id)
    if allowed is None:
        return
    allowed_set = set(allowed)
    invalid = [mid for mid in (menu_ids or []) if mid not in allowed_set]
    if invalid:
        raise ApiException("所选菜单超出当前租户套餐范围")
