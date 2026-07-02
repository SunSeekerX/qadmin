# 租户/套餐路由（对齐 NestJS TenantController + TenantPackageController）
# 整组 @TenantIgnore + PlatformAdminGuard：仅平台超管（tenantId=0）可操作；公开接口单独放行
# 静态路径 simple-list / get-id-by-* / register / list / enabled-list 必须声明在 /{id} 之前
from typing import Optional

from fastapi import APIRouter, Depends
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user, require_perm, tenant_ignore, throttle
from app.common.oper_log import oper_log
from app.core import tenant_context
from app.core.redis_keys import AdminKeys
from app.core.response import ApiException, ok, ok_data, ok_page
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.system import tenant_service
from app.modules.system.tenant_dto import (
    AddPackageDto,
    AddTenantDto,
    RegisterTenantDto,
    UpdatePackageDto,
    UpdateTenantDto,
)

# 整组 @TenantIgnore（对齐 NestJS TenantController/TenantPackageController 整类装饰）：
# 租户表/套餐表自身不隔离，且超管切到任意(含停用/过期)租户后仍需能管理，故鉴权前即跳过租户校验与行级过滤。
# router 级 dependencies 由 FastAPI 保证先于端点签名依赖(get_current_user)执行
router = APIRouter(dependencies=[Depends(tenant_ignore)])


# 取操作人 userName（登录时缓存在 admin:userName:token:{userId}，对齐 NestJS UserInfoPipe）
async def _oper_name(user: dict) -> str:
    name = await redis.get(AdminKeys.name(user["userId"]))
    return name or ""


# 平台超管守卫（对齐 PlatformAdminGuard）：在权限校验之上再确认 tenantId=0，防租户管理员越权操作平台资源
def require_platform_admin(*perms: str):
    async def _dep(user: dict = Depends(require_perm(*perms))) -> dict:
        if user["tenantId"] != 0:
            raise ApiException("仅平台超级管理员可操作", 403)
        return user

    return _dep


# ========== 公开接口（登录前/无需登录）==========


# 启用租户列表（登录前下拉用，公开）
@router.get("/system/tenant/simple-list")
async def simple_list(db: AsyncSession = Depends(get_db)):
    with tenant_context.ignore():
        return ok_data(await tenant_service.get_simple_list(db))


# 按域名取启用租户编号（登录页自动定位，公开）
@router.get("/system/tenant/get-id-by-website")
async def get_id_by_website(website: Optional[str] = None, db: AsyncSession = Depends(get_db)):
    with tenant_context.ignore():
        return ok_data(await tenant_service.get_tenant_id_by_website(db, website or ""))


# 按租户名取启用租户编号（公开）
@router.get("/system/tenant/get-id-by-name")
async def get_id_by_name(name: Optional[str] = None, db: AsyncSession = Depends(get_db)):
    with tenant_context.ignore():
        return ok_data(await tenant_service.get_tenant_id_by_name(db, name or ""))


# 租户自助注册（公开，图形验证码 + 限流防滥用）
# 限流对齐 NestJS @Throttle 5/60s（按 IP，防滥用）
@router.post("/system/tenant/register", dependencies=[Depends(throttle("tenant_register", 5, 60))])
async def register(body: RegisterTenantDto, db: AsyncSession = Depends(get_db)):
    with tenant_context.ignore():
        await tenant_service.register_tenant(db, body.model_dump())
    return ok()


# ========== 租户管理（平台超管）==========


# 分页查询租户
@router.get("/system/tenant/list")
async def list_tenant(
    db: AsyncSession = Depends(get_db),
    user: dict = Depends(require_platform_admin("system:tenant:query")),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    name: Optional[str] = None,
    status: Optional[str] = None,
):
    query = {"pageNum": pageNum, "pageSize": pageSize, "name": name, "status": status}
    with tenant_context.ignore():
        rows, total = await tenant_service.list_tenant(db, query)
    return ok_page(rows, total)


# 新增租户
@router.post("/system/tenant", dependencies=[Depends(oper_log("租户管理", "2"))])
async def add_tenant(
    body: AddTenantDto,
    user: dict = Depends(require_platform_admin("system:tenant:add")),
    db: AsyncSession = Depends(get_db),
):
    with tenant_context.ignore():
        await tenant_service.create_tenant(db, body.model_dump(), await _oper_name(user))
    return ok()


# 编辑租户
@router.put("/system/tenant", dependencies=[Depends(oper_log("租户管理", "3"))])
async def update_tenant(
    body: UpdateTenantDto,
    user: dict = Depends(require_platform_admin("system:tenant:edit")),
    db: AsyncSession = Depends(get_db),
):
    with tenant_context.ignore():
        await tenant_service.update_tenant(db, body.model_dump(), await _oper_name(user))
    return ok()


# 租户详情
@router.get("/system/tenant/{tenant_id}")
async def get_tenant(
    tenant_id: int,
    user: dict = Depends(require_platform_admin("system:tenant:query")),
    db: AsyncSession = Depends(get_db),
):
    with tenant_context.ignore():
        return ok_data(await tenant_service.find_tenant_by_id(db, tenant_id))


# 删除租户（ids 逗号分隔）
@router.delete("/system/tenant/{ids}", dependencies=[Depends(oper_log("租户管理", "4"))])
async def delete_tenant(
    ids: str,
    user: dict = Depends(require_platform_admin("system:tenant:remove")),
    db: AsyncSession = Depends(get_db),
):
    tenant_ids = [int(x) for x in ids.split(",") if x]
    with tenant_context.ignore():
        await tenant_service.delete_tenant(db, tenant_ids, await _oper_name(user))
    return ok()


# ========== 租户套餐管理（平台超管）==========


# 启用套餐列表（新增/编辑租户时下拉用，仅需登录平台超管，无单独权限串对齐 NestJS）
@router.get("/system/tenant-package/enabled-list")
async def enabled_list(
    user: dict = Depends(get_current_user),
    db: AsyncSession = Depends(get_db),
):
    if user["tenantId"] != 0:
        raise ApiException("仅平台超级管理员可操作", 403)
    with tenant_context.ignore():
        return ok_data(await tenant_service.list_enabled_package(db))


# 分页查询套餐
@router.get("/system/tenant-package/list")
async def list_package(
    db: AsyncSession = Depends(get_db),
    user: dict = Depends(require_platform_admin("system:tenant:query")),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    name: Optional[str] = None,
    status: Optional[str] = None,
):
    query = {"pageNum": pageNum, "pageSize": pageSize, "name": name, "status": status}
    with tenant_context.ignore():
        rows, total = await tenant_service.list_package(db, query)
    return ok_page(rows, total)


# 新增套餐
@router.post("/system/tenant-package", dependencies=[Depends(oper_log("租户套餐", "2"))])
async def add_package(
    body: AddPackageDto,
    user: dict = Depends(require_platform_admin("system:tenant:add")),
    db: AsyncSession = Depends(get_db),
):
    with tenant_context.ignore():
        await tenant_service.add_package(db, body.model_dump())
    return ok()


# 编辑套餐（菜单变化级联更新该套餐下所有租户角色权限）
@router.put("/system/tenant-package", dependencies=[Depends(oper_log("租户套餐", "3"))])
async def update_package(
    body: UpdatePackageDto,
    user: dict = Depends(require_platform_admin("system:tenant:edit")),
    db: AsyncSession = Depends(get_db),
):
    with tenant_context.ignore():
        await tenant_service.update_package(db, body.model_dump())
    return ok()


# 套餐详情
@router.get("/system/tenant-package/{package_id}")
async def get_package(
    package_id: int,
    user: dict = Depends(require_platform_admin("system:tenant:query")),
    db: AsyncSession = Depends(get_db),
):
    with tenant_context.ignore():
        return ok_data(await tenant_service.find_package_by_id(db, package_id))


# 删除套餐（ids 逗号分隔，删前校验无租户在用）
@router.delete("/system/tenant-package/{ids}", dependencies=[Depends(oper_log("租户套餐", "4"))])
async def delete_package(
    ids: str,
    user: dict = Depends(require_platform_admin("system:tenant:remove")),
    db: AsyncSession = Depends(get_db),
):
    package_ids = [int(x) for x in ids.split(",") if x]
    with tenant_context.ignore():
        await tenant_service.delete_package(db, package_ids, await _oper_name(user))
    return ok()
