# 租户服务（对齐 NestJS TenantService + TenantPackageService）
# 登录相关：合法性校验 + 登录页定位（P1 已建，下方 APPEND 完整 CRUD/套餐/自助注册）
# 租户/套餐自身不隔离（@TenantIgnore，仅平台超管 tenant_id=0 操作），故不叠加 tenant_clause
from sqlalchemy import delete, func, insert, select, update

from app.common.error_code import biz_error
from app.core import tenant_context
from app.core.response import ApiException
from app.core.security import hash_bcrypt
from app.libs import parse_time_string, utc_now
from app.modules.system import auth_service, menu_service
from app.modules.system.entities import Role, User, role_menus_menu, user_roles_role
from app.modules.system.tenant_entities import SYSTEM_TENANT_ID, Tenant, TenantPackage


# 校验租户合法（存在/未停用/未过期），供登录与守卫复用
async def valid_tenant(db, tenant_id: int) -> None:
    if tenant_id == SYSTEM_TENANT_ID:
        return
    tenant = (await db.execute(select(Tenant).where(Tenant.tenant_id == tenant_id, Tenant.del_flag == "0"))).scalar_one_or_none()
    if not tenant:
        raise biz_error("TENANT_NOT_EXIST")
    if tenant.status == "1":
        raise biz_error("TENANT_DISABLED", {"name": tenant.name})
    if tenant.expire_time and tenant.expire_time < utc_now():
        raise biz_error("TENANT_EXPIRED", {"name": tenant.name})


# 启用租户列表（登录页下拉，公开）
async def get_simple_list(db) -> list[dict]:
    rows = (await db.execute(
        select(Tenant.tenant_id, Tenant.name).where(Tenant.del_flag == "0", Tenant.status == "0").order_by(Tenant.create_time)
    )).all()
    return [{"tenantId": r.tenant_id, "name": r.name} for r in rows]


# 按绑定域名定位启用租户编号（登录页按域名自动选租户，公开）
async def get_tenant_id_by_website(db, website: str) -> int | None:
    if not website:
        return None
    row = (await db.execute(
        select(Tenant.tenant_id).where(Tenant.website == website, Tenant.del_flag == "0", Tenant.status == "0").order_by(Tenant.tenant_id)
    )).first()
    return row.tenant_id if row else None


# 按租户名定位启用租户编号（登录页按名取号，公开，对齐 getTenantIdByName）
async def get_tenant_id_by_name(db, name: str) -> int | None:
    if not name:
        return None
    row = (await db.execute(
        select(Tenant.tenant_id).where(Tenant.name == name, Tenant.del_flag == "0", Tenant.status == "0")
    )).first()
    return row.tenant_id if row else None


# 全部启用租户编号（定时任务按租户遍历用）
async def get_tenant_id_list(db) -> list[int]:
    rows = (await db.execute(
        select(Tenant.tenant_id).where(Tenant.del_flag == "0", Tenant.status == "0")
    )).all()
    return [row.tenant_id for row in rows]


# ========== 租户 CRUD（@TenantIgnore，仅平台超管操作，自身不隔离）==========


# 租户行 -> 平铺 dict（字段 camelCase 对齐前端，对齐 NestJS 直接返回实体）
def _tenant_to_dict(row: Tenant) -> dict:
    return {
        "tenantId": row.tenant_id,
        "name": row.name,
        "contactName": row.contact_name,
        "contactMobile": row.contact_mobile,
        "website": row.website,
        "contactUserId": row.contact_user_id,
        "status": row.status,
        "packageId": row.package_id,
        "expireTime": row.expire_time,
        "accountCount": row.account_count,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 分页查询租户（name 模糊，status 精确，按 createTime 升序，对齐 list）
async def list_tenant(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(Tenant).where(Tenant.del_flag == "0")
    if query.get("name"):
        stmt = stmt.where(Tenant.name.like(f"%{query['name']}%"))
    if query.get("status"):
        stmt = stmt.where(Tenant.status == query["status"])
    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    rows = (await db.execute(stmt.order_by(Tenant.create_time).offset(skip).limit(page_size))).scalars().all()
    return [_tenant_to_dict(row) for row in rows], total


# 按 id 查询单条（未删除，对齐 findById）
async def find_tenant_by_id(db, tenant_id: int) -> dict | None:
    row = (await db.execute(
        select(Tenant).where(Tenant.tenant_id == tenant_id, Tenant.del_flag == "0")
    )).scalar_one_or_none()
    return _tenant_to_dict(row) if row else None


# 校验租户名唯一（排除自身，对齐 validNameDuplicate）
async def _valid_tenant_name_duplicate(db, name: str, exclude_id: int | None = None) -> None:
    exist = (await db.execute(select(Tenant).where(Tenant.name == name, Tenant.del_flag == "0"))).scalar_one_or_none()
    if exist and exist.tenant_id != exclude_id:
        raise ApiException("租户名已存在，请更换")


# 校验绑定域名唯一（空域名不参与，对齐 validWebsiteDuplicate）
async def _valid_website_duplicate(db, website: str | None, exclude_id: int | None = None) -> None:
    if not website:
        return
    exist = (await db.execute(select(Tenant).where(Tenant.website == website, Tenant.del_flag == "0"))).scalar_one_or_none()
    if exist and exist.tenant_id != exclude_id:
        raise ApiException("该域名已被其他租户绑定，请更换")


# 新增租户：建租户 -> 在租户上下文内建管理员角色 + 管理员用户 -> 回填 contactUserId（对齐 createTenant）
async def create_tenant(db, dto: dict, create_by: str) -> int:
    await _valid_tenant_name_duplicate(db, dto["name"])
    await _valid_website_duplicate(db, dto.get("website"))
    pkg = await valid_package(db, dto["packageId"])

    now = utc_now()
    expire_time = parse_time_string(dto["expireTime"]) if dto.get("expireTime") else None
    # 1. 建租户记录
    result = await db.execute(insert(Tenant).values(
        name=dto["name"],
        contact_name=dto.get("contactName") or "",
        contact_mobile=dto.get("contactMobile") or "",
        website=dto.get("website") or None,  # 空存 NULL 避免 uk_website 唯一冲突（对齐 NestJS）
        status=dto.get("status") or "0",
        package_id=dto["packageId"],
        expire_time=expire_time,
        account_count=dto.get("accountCount") or 0,
        del_flag="0",
        remark=dto.get("remark") or "",
        create_by=create_by, update_by=create_by, create_time=now, update_time=now,
    ))
    tenant_id = result.inserted_primary_key[0]

    # 2. 在新租户上下文内建管理员角色 + 用户（手动写 tenant_id，对齐 runWithTenant）
    menus = await menu_service.list_by_ids(db, pkg["menuIds"])
    menu_ids = [menu.menu_id for menu in menus]
    role_result = await db.execute(insert(Role).values(
        role_name="租户管理员",
        # 用 tenant_admin 而非 admin：admin 在登录态会被授予 *:*:* 全局旁路，
        # 租户管理员的权限必须由套餐菜单计算，限定在本租户可用范围内
        role_key="tenant_admin",
        role_sort=0,
        data_scope="1",
        menu_check_strictly=1,
        dept_check_strictly=1,
        status="0",
        del_flag="0",
        remark="系统自动生成",
        tenant_id=tenant_id,
        create_by=create_by, update_by=create_by, create_time=now, update_time=now,
    ))
    role_id = role_result.inserted_primary_key[0]
    if menu_ids:
        await db.execute(insert(role_menus_menu).values(
            [{"role_id": role_id, "menu_id": mid} for mid in menu_ids]
        ))

    user_result = await db.execute(insert(User).values(
        user_name=dto["username"],
        nick_name=dto["username"],
        user_type="00",
        password=hash_bcrypt(dto["password"]),
        salt="",
        status="0",
        del_flag="0",
        login_ip="",
        allow_multi_session=0,
        tenant_id=tenant_id,
        create_by=create_by, update_by=create_by, create_time=now, update_time=now,
    ))
    user_id = user_result.inserted_primary_key[0]
    await db.execute(insert(user_roles_role).values({"user_id": user_id, "role_id": role_id}))

    # 3. 回填租户管理员用户编号
    await db.execute(update(Tenant).where(Tenant.tenant_id == tenant_id).values(
        contact_user_id=user_id, update_time=utc_now()
    ))
    await db.commit()
    return tenant_id


# 编辑租户；套餐变化时级联更新该租户角色权限（对齐 updateTenant）
async def update_tenant(db, dto: dict, update_by: str) -> None:
    old = (await db.execute(
        select(Tenant).where(Tenant.tenant_id == dto["tenantId"], Tenant.del_flag == "0")
    )).scalar_one_or_none()
    if not old:
        raise ApiException("租户不存在")
    if old.package_id == SYSTEM_TENANT_ID:
        raise ApiException("系统租户不允许修改")
    await _valid_tenant_name_duplicate(db, dto["name"], dto["tenantId"])
    await _valid_website_duplicate(db, dto.get("website"), dto["tenantId"])
    pkg = await valid_package(db, dto["packageId"])
    expire_time = parse_time_string(dto["expireTime"]) if dto.get("expireTime") else None
    await db.execute(update(Tenant).where(Tenant.tenant_id == dto["tenantId"]).values(
        name=dto["name"],
        contact_name=dto.get("contactName") or "",
        contact_mobile=dto.get("contactMobile") or "",
        website=dto.get("website") or None,  # 空存 NULL 避免 uk_website 唯一冲突（对齐 NestJS）
        status=dto.get("status") or "0",
        package_id=dto["packageId"],
        expire_time=expire_time,
        account_count=dto.get("accountCount") or 0,
        update_by=update_by, update_time=utc_now(),
    ))
    if old.package_id != dto["packageId"]:
        await _update_tenant_role_menu(db, dto["tenantId"], pkg["menuIds"])
    await db.commit()


# 删除租户（系统租户禁删，逻辑删除 del_flag=2，对齐 deleteTenant）
async def delete_tenant(db, tenant_ids: list[int], update_by: str) -> None:
    if not tenant_ids:
        return
    for tenant_id in tenant_ids:
        row = (await db.execute(
            select(Tenant.package_id).where(Tenant.tenant_id == tenant_id, Tenant.del_flag == "0")
        )).first()
        if row and row.package_id == SYSTEM_TENANT_ID:
            raise ApiException("系统租户不允许删除")
    await db.execute(update(Tenant).where(Tenant.tenant_id.in_(tenant_ids)).values(
        del_flag="2", update_by=update_by, update_time=utc_now()
    ))
    await db.commit()


# 套餐菜单变更时级联更新某租户角色权限：管理员角色替换为套餐菜单，其他角色取交集（对齐 updateTenantRoleMenu）
async def _update_tenant_role_menu(db, tenant_id: int, menu_ids: list[int]) -> None:
    menus = await menu_service.list_by_ids(db, menu_ids)
    valid_menu_ids = {menu.menu_id for menu in menus}
    roles = (await db.execute(
        select(Role).where(Role.tenant_id == tenant_id, Role.del_flag == "0")
    )).scalars().all()
    for role in roles:
        if role.role_key == "tenant_admin":
            new_menu_ids = list(valid_menu_ids)
        else:
            current = {
                r.menu_id
                for r in (await db.execute(
                    select(role_menus_menu.c.menu_id).where(role_menus_menu.c.role_id == role.role_id)
                )).all()
            }
            new_menu_ids = [mid for mid in current if mid in valid_menu_ids]
        await db.execute(delete(role_menus_menu).where(role_menus_menu.c.role_id == role.role_id))
        if new_menu_ids:
            await db.execute(insert(role_menus_menu).values(
                [{"role_id": role.role_id, "menu_id": mid} for mid in new_menu_ids]
            ))
        await db.execute(update(Role).where(Role.role_id == role.role_id).values(update_time=utc_now()))


# 套餐菜单变更入口：更新所有用该套餐的租户（对齐 onPackageMenuChange）
async def on_package_menu_change(db, package_id: int, menu_ids: list[int]) -> None:
    tenants = (await db.execute(
        select(Tenant.tenant_id).where(Tenant.package_id == package_id, Tenant.del_flag == "0")
    )).all()
    for tenant in tenants:
        await _update_tenant_role_menu(db, tenant.tenant_id, menu_ids)


# 统计仍在使用某套餐的租户数（删除套餐前校验，对齐 countByPackageId）
async def count_by_package_id(db, package_id: int) -> int:
    return (await db.execute(
        select(func.count()).select_from(Tenant).where(Tenant.package_id == package_id, Tenant.del_flag == "0")
    )).scalar_one()


# 租户自助注册：受系统配置开关与默认套餐控制，复用 create_tenant（公开，对齐 registerTenant）
async def register_tenant(db, dto: dict) -> int:
    # 延迟导入规避 service 间环依赖
    from app.modules.system import config_service

    enabled = await config_service.lazy_find_by_config_key(db, "tenant_register_enabled")
    if enabled not in ("true", "1", "Y"):
        raise ApiException("租户注册未开放")
    # 防滥用：自助注册必须通过图形验证码（uuid+code），配合路由层限流
    await auth_service.check_img_captcha(dto["uuid"], dto["code"])
    package_id_str = await config_service.lazy_find_by_config_key(db, "tenant_register_package_id")
    if not package_id_str or not package_id_str.isdigit() or int(package_id_str) <= 0:
        raise ApiException("租户注册套餐未配置")
    add_dto = {
        "name": dto["name"],
        "contactName": dto.get("contactName") or "",
        "contactMobile": dto.get("contactMobile") or "",
        "website": "",
        "status": "0",
        "packageId": int(package_id_str),
        "expireTime": None,
        "accountCount": 0,
        "username": dto["username"],
        "password": dto["password"],
    }
    return await create_tenant(db, add_dto, "register")


# ========== 租户套餐 CRUD（@TenantIgnore）==========


# 某租户套餐可用菜单编号；系统租户(0)返回 None=不受套餐限制；套餐缺失返回 []（对齐 getTenantAllowedMenuIds）
async def get_tenant_allowed_menu_ids(db, tenant_id: int) -> list[int] | None:
    if tenant_id == SYSTEM_TENANT_ID:
        return None
    tenant = (await db.execute(
        select(Tenant).where(Tenant.tenant_id == tenant_id, Tenant.del_flag == "0")
    )).scalar_one_or_none()
    if not tenant:
        return []
    pkg = (await db.execute(
        select(TenantPackage).where(TenantPackage.package_id == tenant.package_id, TenantPackage.del_flag == "0")
    )).scalar_one_or_none()
    return pkg.menu_ids if pkg else []


# 套餐行 -> 平铺 dict（字段 camelCase 对齐前端）
def _package_to_dict(row: TenantPackage) -> dict:
    return {
        "packageId": row.package_id,
        "name": row.name,
        "status": row.status,
        "menuIds": row.menu_ids,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 分页查询套餐（name 模糊，status 精确，按 createTime 升序，对齐 package list）
async def list_package(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(TenantPackage).where(TenantPackage.del_flag == "0")
    if query.get("name"):
        stmt = stmt.where(TenantPackage.name.like(f"%{query['name']}%"))
    if query.get("status"):
        stmt = stmt.where(TenantPackage.status == query["status"])
    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    rows = (await db.execute(stmt.order_by(TenantPackage.create_time).offset(skip).limit(page_size))).scalars().all()
    return [_package_to_dict(row) for row in rows], total


# 启用套餐列表（新增/编辑租户时下拉用，对齐 listEnabled）
async def list_enabled_package(db) -> list[dict]:
    rows = (await db.execute(
        select(TenantPackage.package_id, TenantPackage.name)
        .where(TenantPackage.del_flag == "0", TenantPackage.status == "0")
        .order_by(TenantPackage.create_time)
    )).all()
    return [{"packageId": r.package_id, "name": r.name} for r in rows]


# 按 id 查询套餐（未删除，对齐 package findById）
async def find_package_by_id(db, package_id: int) -> dict | None:
    row = (await db.execute(
        select(TenantPackage).where(TenantPackage.package_id == package_id, TenantPackage.del_flag == "0")
    )).scalar_one_or_none()
    return _package_to_dict(row) if row else None


# 校验套餐合法（存在/未停用），返回套餐 dict（对齐 validPackage）
async def valid_package(db, package_id: int) -> dict:
    pkg = await find_package_by_id(db, package_id)
    if not pkg:
        raise ApiException("租户套餐不存在")
    if pkg["status"] == "1":
        raise ApiException(f"套餐【{pkg['name']}】已被停用")
    return pkg


# 校验套餐名唯一（排除自身，对齐 package validNameDuplicate）
async def _valid_package_name_duplicate(db, name: str, exclude_id: int | None = None) -> None:
    exist = (await db.execute(
        select(TenantPackage).where(TenantPackage.name == name, TenantPackage.del_flag == "0")
    )).scalar_one_or_none()
    if exist and exist.package_id != exclude_id:
        raise ApiException("套餐名已存在，请更换")


# 新增套餐（对齐 addPackage）
async def add_package(db, dto: dict) -> None:
    await _valid_package_name_duplicate(db, dto["name"])
    now = utc_now()
    await db.execute(insert(TenantPackage).values(
        name=dto["name"],
        status=dto.get("status") or "0",
        menu_ids=dto.get("menuIds") or [],
        del_flag="0",
        remark=dto.get("remark") or "",
        create_time=now, update_time=now, create_by="", update_by="",
    ))
    await db.commit()


# 编辑套餐；菜单变化时级联更新该套餐下所有租户的角色权限（对齐 updatePackage）
async def update_package(db, dto: dict) -> None:
    old = await find_package_by_id(db, dto["packageId"])
    if not old:
        raise ApiException("套餐不存在")
    await _valid_package_name_duplicate(db, dto["name"], dto["packageId"])
    new_menu_ids = dto.get("menuIds") or []
    menu_changed = sorted(old["menuIds"]) != sorted(new_menu_ids)
    await db.execute(update(TenantPackage).where(TenantPackage.package_id == dto["packageId"]).values(
        name=dto["name"],
        status=dto.get("status") or "0",
        menu_ids=new_menu_ids,
        update_time=utc_now(),
    ))
    if menu_changed:
        await on_package_menu_change(db, dto["packageId"], new_menu_ids)
    await db.commit()


# 删除套餐：删除前校验无租户在用，防悬空 package_id（逻辑删除，对齐 package delete）
async def delete_package(db, package_ids: list[int], update_by: str) -> None:
    if not package_ids:
        return
    for package_id in package_ids:
        used = await count_by_package_id(db, package_id)
        if used > 0:
            pkg = await find_package_by_id(db, package_id)
            name = pkg["name"] if pkg else package_id
            raise ApiException(f"套餐【{name}】仍被 {used} 个租户使用，无法删除")
    await db.execute(update(TenantPackage).where(TenantPackage.package_id.in_(package_ids)).values(
        del_flag="2", update_by=update_by, update_time=utc_now()
    ))
    await db.commit()
