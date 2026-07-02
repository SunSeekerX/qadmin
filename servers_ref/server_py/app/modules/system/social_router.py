# 社交登录路由（对齐 NestJS SocialController，路径绝对 /system/social）
# 静态路径 client/list 必须声明在 client/{id} 之前，避免被路径参数吞掉
from typing import Optional

from fastapi import APIRouter, Depends, Query, Request
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user, require_perm
from app.common.error_code import biz_error
from app.common.oper_log import oper_log
from app.core import tenant_context
from app.core.redis_keys import AdminKeys
from app.core.response import ApiException, ok, ok_data, ok_page
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.login import login_service
from app.modules.system import social_service, tenant_service, user_service
from app.modules.system.social_dto import SocialBindDto, SocialClientAddDto, SocialClientUpdateDto, SocialLoginDto

router = APIRouter()


# 取操作人 userName（登录时缓存在 admin:userName:token:{userId}，对齐 NestJS UserInfoPipe）
async def _oper_name(user: dict) -> str:
    name = await redis.get(AdminKeys.name(user["userId"]))
    return name or ""


# 提取请求 IP 与 UA（对齐 login_router._req_info，社交登录发 token 需登录日志）
def _req_info(request: Request) -> dict:
    xff = request.headers.get("x-forwarded-for")
    if xff:
        ip = xff.split(",")[0].strip()
    else:
        ip = request.client.host if request.client else ""
    return {"ip": ip.replace("::ffff:", ""), "user_agent": request.headers.get("user-agent") or ""}


# 获取授权跳转地址（公开，对齐 @Public authorize-url）
@router.get("/system/social/authorize-url")
async def authorize_url(
    type: str,
    redirectUri: str = Query(...),
    state: Optional[str] = None,
    db: AsyncSession = Depends(get_db),
):
    return ok_data(await social_service.build_authorize_url(db, type, redirectUri, state))


# 社交登录（公开，未绑定返回 bound:false 引导账号密码绑定，对齐 @Public login）
# bound:false 走 ok_data 包一层（拦截器 AjaxResult.success({data:{bound}}) → data.bound，前端读 res.data.bound）
@router.post("/system/social/login")
async def login(body: SocialLoginDto, request: Request, db: AsyncSession = Depends(get_db)):
    user_id = await social_service.resolve_login_user(db, body.type, body.code, body.redirectUri)
    if not user_id:
        return ok_data({"bound": False})
    # 发放社交登录令牌（对齐 issueTokenForSocial）：租户号取自被绑定用户真实归属，不信任客户端 tenant-id
    if not tenant_context.is_enabled():
        with tenant_context.ignore():
            user = await user_service.find_by_id(db, user_id)
        if not user:
            return ok_data({"bound": False})
        result = await login_service.issue_token(db, user, _req_info(request))
        return ok(result)
    # 按 userId 全局查真实租户与状态，校验用户未删除/未停用、租户存在/未停用/未过期，再在真实租户上下文内签发
    auth_row = await user_service.find_auth_row(db, user_id)
    if not auth_row or auth_row["delFlag"] != "0":
        raise biz_error("USER_NOT_EXIST")
    if auth_row["status"] != "0":
        raise biz_error("USER_DISABLED")
    await tenant_service.valid_tenant(db, auth_row["tenantId"])
    with tenant_context.with_store(auth_row["tenantId"]):
        user = await user_service.find_by_id(db, user_id)
        result = await login_service.issue_token(db, user, _req_info(request))
    return ok(result)


# 我的社交绑定列表（需登录，对齐 my-binds）
@router.get("/system/social/my-binds")
async def my_binds(user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    return ok_data(await social_service.my_binds(db, user["userId"]))


# 绑定第三方账号到当前用户（需登录，对齐 bind）
@router.post("/system/social/bind", dependencies=[Depends(oper_log("社交账号绑定", "5"))])
async def bind(body: SocialBindDto, user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    await social_service.bind(db, user["userId"], body.type, body.code, body.redirectUri)
    return ok()


# 解绑第三方账号（需登录，对齐 unbind/:type）
@router.delete("/system/social/unbind/{type}")
async def unbind(type: str, user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    await social_service.unbind(db, user["userId"], type)
    return ok()


# ========== 客户端配置 ==========


# 分页查询客户端
@router.get("/system/social/client/list", dependencies=[Depends(require_perm("system:social-client:query"))])
async def client_list(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    name: Optional[str] = None,
    status: Optional[str] = None,
):
    query = {"pageNum": pageNum, "pageSize": pageSize, "name": name, "status": status}
    rows, total = await social_service.client_list(db, query)
    return ok_page(rows, total)


# 客户端详情
@router.get("/system/social/client/{id}", dependencies=[Depends(require_perm("system:social-client:query"))])
async def client_detail(id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await social_service.find_client_by_id(db, id))


# 新增客户端
@router.post("/system/social/client", dependencies=[Depends(oper_log("社交客户端", "2"))])
async def add_client(
    body: SocialClientAddDto,
    user: dict = Depends(require_perm("system:social-client:add")),
    db: AsyncSession = Depends(get_db),
):
    await social_service.add_client(db, body.model_dump(), await _oper_name(user))
    return ok()


# 编辑客户端
@router.put("/system/social/client", dependencies=[Depends(oper_log("社交客户端", "3"))])
async def update_client(
    body: SocialClientUpdateDto,
    user: dict = Depends(require_perm("system:social-client:edit")),
    db: AsyncSession = Depends(get_db),
):
    await social_service.update_client(db, body.model_dump(), await _oper_name(user))
    return ok()


# 删除客户端（ids 逗号分隔）
@router.delete("/system/social/client/{ids}", dependencies=[Depends(require_perm("system:social-client:remove"))])
async def delete_client(ids: str, db: AsyncSession = Depends(get_db)):
    id_list = [int(x) for x in ids.split(",") if x]
    await social_service.delete_client(db, id_list)
    return ok()
