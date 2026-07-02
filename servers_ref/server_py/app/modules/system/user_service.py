# 用户服务（P1 仅登录/鉴权所需查询）；完整 CRUD 在文件末尾 P2 APPEND
from datetime import timedelta

from sqlalchemy import delete, func, insert, select, text, update
from sqlalchemy.orm import aliased

from app.common.tenant_repo import tenant_clause
from app.core import tenant_context
from app.core.redis_keys import AdminKeys, clear_user_session_cache
from app.core.response import ApiException
from app.core.security import check_bcrypt, hash_bcrypt
from app.infra.redis import redis
from app.libs import parse_time_string, utc_now
from app.modules.system import dept_service, role_service
from app.modules.system.entities import Dept, Post, Role, User, user_posts_post, user_roles_role

# 超级管理员账号固定 user_id=1，受保护：禁止停用/改角色/重置密码/删除（对齐 NestJS SUPER_ADMIN_USER_ID）
SUPER_ADMIN_USER_ID = 1


# 超级管理员账号(user_id=1)受保护，禁止停用/改角色/重置密码/删除（对齐 assertNotSuperAdminUser）
def _assert_not_super_admin_user(user_id: int) -> None:
    if int(user_id) == SUPER_ADMIN_USER_ID:
        raise ApiException("超级管理员账号受保护，不允许该操作")


# 禁止经管理接口把超级管理员角色(role_key='admin')授予账号，防绕过角色锚点保护（对齐 assertNoSuperAdminRole）
async def _assert_no_super_admin_role(db, role_ids: list[int] | None) -> None:
    if not role_ids:
        return
    with tenant_context.ignore():
        admin_role = (await db.execute(
            select(Role.role_id).where(Role.role_id.in_(role_ids), Role.role_key == "admin")
        )).first()
    if admin_role:
        raise ApiException("超级管理员角色不允许通过该接口分配")


# 登录用：按用户名取用户，排除停用/删除，叠加租户过滤
async def find_one_by_username(db, username: str) -> User | None:
    stmt = select(User).where(User.user_name == username, User.del_flag == "0", User.status == "0")
    clause = tenant_clause(User)
    if clause is not None:
        stmt = stmt.where(clause)
    return (await db.execute(stmt)).scalar_one_or_none()


# 按 id 取用户（含 allow_multi_session），叠加租户过滤
async def find_by_id(db, user_id: int) -> User | None:
    stmt = select(User).where(User.user_id == user_id)
    clause = tenant_clause(User)
    if clause is not None:
        stmt = stmt.where(clause)
    return (await db.execute(stmt)).scalar_one_or_none()


# 鉴权回源行：真实租户号 + 状态，显式忽略租户过滤
async def find_auth_row(db, user_id: int) -> dict | None:
    with tenant_context.ignore():
        row = (await db.execute(
            select(User.user_id, User.tenant_id, User.status, User.del_flag).where(User.user_id == user_id)
        )).first()
    if not row:
        return None
    return {"tenantId": row.tenant_id, "status": row.status, "delFlag": row.del_flag}


# getInfo/getRouters 用：取用户全量信息（含角色/部门/岗位），排除停用/删除
async def find_one_user_all_by_id(db, user_id: int) -> dict | None:
    stmt = select(User).where(User.user_id == user_id, User.del_flag == "0", User.status == "0")
    clause = tenant_clause(User)
    if clause is not None:
        stmt = stmt.where(clause)
    user = (await db.execute(stmt)).scalar_one_or_none()
    if not user:
        return None

    # 角色（del_flag=0 且 status=0）；带 data_scope 供数据范围拦截器从缓存读取
    role_rows = (await db.execute(
        select(Role.role_id, Role.role_key, Role.role_name, Role.data_scope)
        .join(user_roles_role, Role.role_id == user_roles_role.c.role_id)
        .where(user_roles_role.c.user_id == user_id, Role.del_flag == "0", Role.status == "0")
    )).all()
    roles = [{"roleId": r.role_id, "roleKey": r.role_key, "roleName": r.role_name, "dataScope": r.data_scope} for r in role_rows]

    # 部门（del_flag=0 且 status=0）
    dept = None
    if user.dept_id is not None:
        dept_row = (await db.execute(
            select(Dept.dept_id, Dept.dept_name).where(Dept.dept_id == user.dept_id, Dept.del_flag == "0", Dept.status == "0")
        )).first()
        if dept_row:
            dept = {"deptId": dept_row.dept_id, "deptName": dept_row.dept_name}

    # 岗位
    post_rows = (await db.execute(
        select(Post.post_id, Post.post_name)
        .join(user_posts_post, Post.post_id == user_posts_post.c.post_id)
        .where(user_posts_post.c.user_id == user_id)
    )).all()

    return {
        "userId": user.user_id,
        "userName": user.user_name,
        "nickName": user.nick_name,
        "userType": user.user_type,
        "email": user.email,
        "phonenumber": user.phonenumber,
        "sex": user.sex,
        "avatar": user.avatar,
        "status": user.status,
        "loginIp": user.login_ip,
        "remark": user.remark,
        "tenantId": user.tenant_id,
        "deptId": user.dept_id,
        "dept": dept,
        "roles": roles,
        "posts": [{"postId": p.post_id, "postName": p.post_name} for p in post_rows],
    }


# ========== P2 CRUD（APPEND，对齐 NestJS UserService/UserController）==========
# 隔离表 user 查询/删除/改加 tenant_clause 过滤；多对多用关联表 user_roles_role / user_posts_post 手动 join/insert/delete


# 用户列表行 -> 平铺 dict（含 dept 子对象，对齐 NestJS getMany 实体 + leftJoin dept）
def _list_row_to_dict(user: User, dept: dict | None) -> dict:
    return {
        "userId": user.user_id,
        "userName": user.user_name,
        "nickName": user.nick_name,
        "userType": user.user_type,
        "email": user.email,
        "phonenumber": user.phonenumber,
        "sex": user.sex,
        "avatar": user.avatar,
        "status": user.status,
        "loginIp": user.login_ip,
        "loginDate": user.login_date,
        "remark": user.remark,
        "createBy": user.create_by,
        "createTime": user.create_time,
        "deptId": user.dept_id,
        "dept": dept,
    }


# 分页查询用户列表（userName/phonenumber 模糊，status 精确，deptId 走 mpath 子树过滤，params 日期范围按 create_time）
# data_scope_sql: 数据范围 SQL 片段（dept/user2 别名），由 data_scope 依赖算出；空串=不限（对齐 NestJS dataScope）
async def list_user(db, query: dict, data_scope_sql: str = "") -> tuple[list[dict], int]:
    conditions = [User.del_flag == "0"]
    clause = tenant_clause(User)
    if clause is not None:
        conditions.append(clause)
    if query.get("userName"):
        conditions.append(User.user_name.like(f"%{query['userName']}%"))
    if query.get("phonenumber"):
        conditions.append(User.phonenumber.like(f"%{query['phonenumber']}%"))
    if query.get("status"):
        conditions.append(User.status == query["status"])
    params = query.get("params")
    if params and params.get("beginTime") and params.get("endTime"):
        begin = parse_time_string(params["beginTime"])
        # endTime 加一天与 NestJS moment().add(1,'day') 对齐
        end = parse_time_string(params["endTime"]) + timedelta(days=1)
        conditions.append(User.create_time.between(begin, end))

    dept_id = query.get("deptId")
    base = select(User)
    count_base = select(func.count()).select_from(User)
    dept_joined = False
    # 数据范围：innerJoin 创建人 user2(user.createBy=user2.userName) + leftJoin dept(别名 dept)，应用范围 SQL 片段
    if data_scope_sql:
        creator = aliased(User, name="user2")
        base = base.join(creator, User.create_by == creator.user_name).outerjoin(Dept, User.dept_id == Dept.dept_id).where(text(data_scope_sql))
        count_base = count_base.join(creator, User.create_by == creator.user_name).outerjoin(Dept, User.dept_id == Dept.dept_id).where(text(data_scope_sql))
        dept_joined = True
    if dept_id:
        # deptId 走部门子树：concat('.', dept.mpath) like '%.deptId.%'
        pattern = f"%.{dept_id}.%"
        if not dept_joined:
            base = base.join(Dept, User.dept_id == Dept.dept_id)
            count_base = count_base.join(Dept, User.dept_id == Dept.dept_id)
        base = base.where(func.concat(".", Dept.mpath).like(pattern))
        count_base = count_base.where(func.concat(".", Dept.mpath).like(pattern))

    total = (await db.execute(count_base.where(*conditions))).scalar_one()
    stmt = base.where(*conditions).order_by(User.create_time.asc())
    page_num = query.get("pageNum")
    page_size = query.get("pageSize")
    if page_size:
        skip = (page_num - 1) * page_size if page_num else 0
        stmt = stmt.offset(skip).limit(page_size)
    users = (await db.execute(stmt)).scalars().all()

    # 批量取部门名（程序关联，不建外键；对齐 leftJoinAndSelect dept）
    dept_ids = {u.dept_id for u in users if u.dept_id is not None}
    dept_map: dict[int, dict] = {}
    if dept_ids:
        dept_rows = (await db.execute(
            select(Dept.dept_id, Dept.dept_name).where(Dept.dept_id.in_(dept_ids))
        )).all()
        dept_map = {d.dept_id: {"deptId": d.dept_id, "deptName": d.dept_name} for d in dept_rows}
    return [_list_row_to_dict(u, dept_map.get(u.dept_id)) for u in users], total


# 命名约定：通过 id 查实体（叠加租户过滤，跨模块调用与归属校验用，对齐 findById）
async def get_by_id(db, user_id: int) -> User | None:
    stmt = select(User).where(User.user_id == user_id)
    clause = tenant_clause(User)
    if clause is not None:
        stmt = stmt.where(clause)
    return (await db.execute(stmt)).scalar_one_or_none()


# 按用户名查（排除删除，叠加租户过滤；新增/编辑重名校验用，对齐 findOneByUserNameState）
async def find_one_by_username_state(db, username: str) -> User | None:
    stmt = select(User).where(User.user_name == username, User.del_flag == "0")
    clause = tenant_clause(User)
    if clause is not None:
        stmt = stmt.where(clause)
    return (await db.execute(stmt)).scalar_one_or_none()


# 取用户全量信息（含角色/部门/岗位 + postIds/roleIds），不限 status/del_flag（对齐 userAllInfo，供 one/profile/authRole 用）
async def user_all_info(db, user_id: int) -> dict | None:
    stmt = select(User).where(User.user_id == user_id)
    clause = tenant_clause(User)
    if clause is not None:
        stmt = stmt.where(clause)
    user = (await db.execute(stmt)).scalar_one_or_none()
    if not user:
        return None

    # 部门（del_flag=0）
    dept = None
    if user.dept_id is not None:
        dept_row = (await db.execute(
            select(Dept.dept_id, Dept.dept_name).where(Dept.dept_id == user.dept_id, Dept.del_flag == "0")
        )).first()
        if dept_row:
            dept = {"deptId": dept_row.dept_id, "deptName": dept_row.dept_name}

    # 岗位
    post_rows = (await db.execute(
        select(Post.post_id, Post.post_name, Post.post_code)
        .join(user_posts_post, Post.post_id == user_posts_post.c.post_id)
        .where(user_posts_post.c.user_id == user_id)
    )).all()
    posts = [{"postId": p.post_id, "postName": p.post_name, "postCode": p.post_code} for p in post_rows]

    # 角色（del_flag=0）
    role_rows = (await db.execute(
        select(Role.role_id, Role.role_key, Role.role_name)
        .join(user_roles_role, Role.role_id == user_roles_role.c.role_id)
        .where(user_roles_role.c.user_id == user_id, Role.del_flag == "0")
    )).all()
    roles = [{"roleId": r.role_id, "roleKey": r.role_key, "roleName": r.role_name} for r in role_rows]

    return {
        "userId": user.user_id,
        "userName": user.user_name,
        "nickName": user.nick_name,
        "userType": user.user_type,
        "email": user.email,
        "phonenumber": user.phonenumber,
        "sex": user.sex,
        "avatar": user.avatar,
        "status": user.status,
        "loginIp": user.login_ip,
        "loginDate": user.login_date,
        "remark": user.remark,
        "tenantId": user.tenant_id,
        "createBy": user.create_by,
        "createTime": user.create_time,
        "deptId": user.dept_id,
        "dept": dept,
        "posts": posts,
        "roles": roles,
        "postIds": [p["postId"] for p in posts],
        "roleIds": [r["roleId"] for r in roles],
    }


# 查询全部角色列表（与 RoleService.list 无筛选时口径一致，叠加租户过滤；对齐 listAllRoles）
async def list_all_roles(db) -> list[dict]:
    conditions = [Role.del_flag == "0"]
    clause = tenant_clause(Role)
    if clause is not None:
        conditions.append(clause)
    rows = (await db.execute(
        select(Role).where(*conditions).order_by(Role.role_sort.asc(), Role.create_time.asc())
    )).scalars().all()
    return [
        {
            "roleId": r.role_id,
            "roleName": r.role_name,
            "roleKey": r.role_key,
            "roleSort": r.role_sort,
            "status": r.status,
            "createBy": r.create_by,
            "createTime": r.create_time,
            "remark": r.remark,
        }
        for r in rows
    ]


# 解析部门归属：传了 deptId 必须属于本租户（dept_service.get_by_id 已按租户过滤），否则拒绝（对齐 resolveDept）
async def _resolve_dept_id(db, dept_id: int | None) -> int | None:
    if not dept_id:
        return None
    dept = await dept_service.get_by_id(db, dept_id)
    if not dept:
        raise ApiException("部门不存在或不属于当前租户")
    return dept.dept_id


# 解析岗位归属：返回数量必须与入参一致，否则含外租户岗位拒绝（对齐 resolvePosts）
# post_service 无 list_by_ids，按 task 约定直接查 Post 实体并叠加租户过滤
async def _resolve_post_ids(db, post_ids: list[int]) -> list[int]:
    if not post_ids:
        return []
    stmt = select(Post.post_id).where(Post.post_id.in_(post_ids))
    clause = tenant_clause(Post)
    if clause is not None:
        stmt = stmt.where(clause)
    owned = list((await db.execute(stmt)).scalars().all())
    if len(owned) != len(set(post_ids)):
        raise ApiException("存在不属于当前租户的岗位，操作被拒绝")
    return owned


# 解析角色归属：返回数量必须与入参一致，否则含外租户角色拒绝（对齐 resolveRoles）
async def _resolve_role_ids(db, role_ids: list[int]) -> list[int]:
    if not role_ids:
        return []
    roles = await role_service.list_by_ids(db, role_ids)
    if len(roles) != len(set(role_ids)):
        raise ApiException("存在不属于当前租户的角色，操作被拒绝")
    return [r["roleId"] if isinstance(r, dict) else r.role_id for r in roles]


# 批量写入用户-岗位/用户-角色关联（一条 INSERT，避免循环逐条）
async def _insert_user_posts(db, user_id: int, post_ids: list[int]) -> None:
    if not post_ids:
        return
    await db.execute(insert(user_posts_post).values(
        [{"user_id": user_id, "post_id": pid} for pid in post_ids]
    ))


async def _insert_user_roles(db, user_id: int, role_ids: list[int]) -> None:
    if not role_ids:
        return
    await db.execute(insert(user_roles_role).values(
        [{"user_id": user_id, "role_id": rid} for rid in role_ids]
    ))


# 新增用户（password=bcrypt(明文)，salt 置空，tenant_id=当前租户；关联 dept/posts/roles）
async def add_user(db, dto: dict, oper: str) -> None:
    await _assert_no_super_admin_role(db, dto.get("roleIds") or [])
    dept_id = await _resolve_dept_id(db, dto.get("deptId"))
    post_ids = await _resolve_post_ids(db, dto.get("postIds") or [])
    role_ids = await _resolve_role_ids(db, dto.get("roleIds") or [])
    salt = ""
    password = ""
    if dto.get("password"):
        password = hash_bcrypt(dto["password"])
    now = utc_now()
    result = await db.execute(insert(User).values(
        user_name=dto["userName"],
        nick_name=dto["nickName"],
        user_type=dto.get("userType") or "00",
        email=dto.get("email"),
        phonenumber=dto.get("phonenumber"),
        sex=dto.get("sex") or "0",
        avatar=dto.get("avatar") or "",
        password=password,
        salt=salt,
        status=dto.get("status") or "0",
        del_flag="0",
        login_ip="",
        dept_id=dept_id,
        allow_multi_session=0,
        remark=dto.get("remark") or "",
        tenant_id=tenant_context.get_required_tenant_id(),
        create_by=oper, update_by=oper, create_time=now, update_time=now,
    ))
    new_user_id = result.inserted_primary_key[0]
    await _insert_user_posts(db, new_user_id, post_ids)
    await _insert_user_roles(db, new_user_id, role_ids)
    await db.commit()


# Excel 导入批量建用户（对齐 NestJS UserService.insert）
# 每行一个用户：userName 必填且租户内不重名；password 缺省给默认；逐行复用新增逻辑（导入量小，无需批量 INSERT）
# 整体单事务：任一行校验失败抛 ApiException 回滚（对齐 NestJS 单事务导入）
async def insert_users(db, rows: list[dict], oper: str) -> int:
    now = utc_now()
    tenant_id = tenant_context.get_required_tenant_id()
    inserted = 0
    for row in rows:
        user_name = row.get("userName")
        if not user_name:
            continue
        exist = await find_one_by_username_state(db, user_name)
        if exist:
            raise ApiException(f"用户名 {user_name} 已存在，导入终止")
        salt = ""
        password = ""
        raw_pwd = row.get("password") or "123456"
        if raw_pwd:
            password = hash_bcrypt(str(raw_pwd))
        await db.execute(insert(User).values(
            user_name=user_name,
            nick_name=row.get("nickName") or user_name,
            user_type="00",
            email=row.get("email"),
            phonenumber=row.get("phonenumber"),
            sex=row.get("sex") or "0",
            avatar="",
            password=password,
            salt=salt,
            status=row.get("status") or "0",
            del_flag="0",
            login_ip="",
            dept_id=None,
            allow_multi_session=0,
            remark="",
            tenant_id=tenant_id,
            create_by=oper, update_by=oper, create_time=now, update_time=now,
        ))
        inserted += 1
    await db.commit()
    return inserted


# 编辑用户（按 id+租户定位，重建 dept/posts/roles 关联；改密版本不变，密码不动）
async def update_user(db, dto: dict, oper: str) -> None:
    user_id = dto["userId"]
    # 超管账号(user_id=1)不经用户管理编辑（防剥离其 admin 角色锚点）
    _assert_not_super_admin_user(user_id)
    exist = await get_by_id(db, user_id)
    if not exist:
        raise ApiException("用户不存在或不属于当前租户")
    await _assert_no_super_admin_role(db, dto.get("roleIds") or [])
    dept_id = await _resolve_dept_id(db, dto.get("deptId"))
    post_ids = await _resolve_post_ids(db, dto.get("postIds") or [])
    role_ids = await _resolve_role_ids(db, dto.get("roleIds") or [])
    stmt = update(User).where(User.user_id == user_id)
    clause = tenant_clause(User)
    if clause is not None:
        stmt = stmt.where(clause)
    await db.execute(stmt.values(
        user_name=dto["userName"],
        nick_name=dto["nickName"],
        user_type=dto.get("userType") or exist.user_type,
        email=dto.get("email"),
        phonenumber=dto.get("phonenumber"),
        sex=dto.get("sex") or "0",
        avatar=dto.get("avatar") or "",
        status=dto.get("status") or "0",
        dept_id=dept_id,
        remark=dto.get("remark") if dto.get("remark") is not None else exist.remark,
        update_by=oper, update_time=utc_now(),
    ))
    # 关联重建：岗位、角色
    await db.execute(delete(user_posts_post).where(user_posts_post.c.user_id == user_id))
    await db.execute(delete(user_roles_role).where(user_roles_role.c.user_id == user_id))
    await _insert_user_posts(db, user_id, post_ids)
    await _insert_user_roles(db, user_id, role_ids)
    await db.commit()
    await _bump_version_if_present(user_id)


# 逻辑删除用户（del_flag='2'，叠加租户过滤；对齐 delete）
async def remove(db, ids: list[int], oper: str) -> None:
    if not ids:
        return
    if SUPER_ADMIN_USER_ID in [int(i) for i in ids]:
        raise ApiException("超级管理员账号不允许删除")
    stmt = update(User).where(User.user_id.in_(ids)).values(del_flag="2", update_by=oper, update_time=utc_now())
    clause = tenant_clause(User)
    if clause is not None:
        stmt = stmt.where(clause)
    await db.execute(stmt)
    await db.commit()


# 重置密码（bcrypt 哈希，salt 置空，改版本强制重登；对齐 resetPwd）
async def reset_pwd(db, user_id: int, password: str, oper: str) -> None:
    _assert_not_super_admin_user(user_id)
    user = await get_by_id(db, user_id)
    if not user:
        raise ApiException("用户不存在或不属于当前租户")
    stmt = update(User).where(User.user_id == user_id).values(
        salt="", password=hash_bcrypt(password), update_by=oper, update_time=utc_now(),
    )
    clause = tenant_clause(User)
    if clause is not None:
        stmt = stmt.where(clause)
    await db.execute(stmt)
    await db.commit()
    await _bump_version_if_present(user_id)


# 更改用户状态（叠加租户过滤；对齐 changeStatus）
async def change_status(db, user_id: int, status: str, oper: str) -> None:
    _assert_not_super_admin_user(user_id)
    stmt = update(User).where(User.user_id == user_id).values(status=status, update_by=oper, update_time=utc_now())
    clause = tenant_clause(User)
    if clause is not None:
        stmt = stmt.where(clause)
    await db.execute(stmt)
    await db.commit()


# 查询用户被分配的角色和角色列表（对齐 authRole，给每个角色打 flag 标记是否已分配）
async def auth_role(db, user_id: int) -> dict:
    rows = await list_all_roles(db)
    user = await user_all_info(db, user_id)
    user_role_ids = set(user["roleIds"]) if user else set()
    roles = []
    for item in rows:
        item = dict(item)
        item["flag"] = item["roleId"] in user_role_ids
        roles.append(item)
    return {"roles": roles, "user": user}


# 给用户分配角色（重建 user_roles_role，含归属校验；对齐 updateAuthRole）
async def update_auth_role(db, user_id: int, role_ids: list[int], oper: str) -> None:
    _assert_not_super_admin_user(user_id)
    await _assert_no_super_admin_role(db, role_ids)
    user = await get_by_id(db, user_id)
    if not user:
        raise ApiException("用户不存在或不属于当前租户")
    final_role_ids = await _resolve_role_ids(db, role_ids)
    await db.execute(update(User).where(User.user_id == user_id).values(update_by=oper, update_time=utc_now()))
    await db.execute(delete(user_roles_role).where(user_roles_role.c.user_id == user_id))
    await _insert_user_roles(db, user_id, final_role_ids)
    await db.commit()
    # 角色变更后失效其登录态，使新权限立即生效（对齐 NestJS clearUserSessionCache）
    await clear_user_session_cache(user_id)


# 更新本人用户信息（昵称/手机/邮箱/性别/头像；叠加租户过滤；对齐 updataProfile）
async def update_profile(db, user_id: int, dto: dict) -> None:
    values = {}
    for field, column in (
        ("nickName", User.nick_name), ("phonenumber", User.phonenumber),
        ("email", User.email), ("sex", User.sex), ("avatar", User.avatar),
    ):
        if dto.get(field) is not None:
            values[column.key] = dto[field]
    if not values:
        return
    values["update_time"] = utc_now()
    stmt = update(User).where(User.user_id == user_id).values(**values)
    clause = tenant_clause(User)
    if clause is not None:
        stmt = stmt.where(clause)
    await db.execute(stmt)
    await db.commit()


# 更新本人密码（bcrypt 校验旧密码，改版本强制重登；对齐 updateSelfPwd）
async def update_self_pwd(db, username: str, old_password: str, new_password: str) -> None:
    user = await find_one_by_username(db, username)
    if not user:
        raise ApiException("用户不存在")
    if not check_bcrypt(old_password, user.password):
        raise ApiException("旧密码错误")
    new_pwd = hash_bcrypt(new_password)
    stmt = update(User).where(User.user_id == user.user_id).values(password=new_pwd, salt="", update_time=utc_now())
    clause = tenant_clause(User)
    if clause is not None:
        stmt = stmt.where(clause)
    await db.execute(stmt)
    await db.commit()
    await _bump_version_if_present(user.user_id)


# 改密后：若 admin:user:version:{uid} 存在则置 2 强制重登（对齐 NestJS USER_VERSION_KEY 逻辑）
async def _bump_version_if_present(user_id: int) -> None:
    if await redis.get(AdminKeys.version(user_id)) is not None:
        await redis.set(AdminKeys.version(user_id), 2)
