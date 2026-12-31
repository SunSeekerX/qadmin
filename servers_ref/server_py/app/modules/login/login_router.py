# 登录路由：对齐 NestJS LoginController + LocalStrategy（登录前置租户/验证码校验内联到这里）
from typing import Optional

from fastapi import APIRouter, Depends, Request
from pydantic import BaseModel
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user
from app.common.error_code import biz_error
from app.core import tenant_context
from app.core.response import ApiException, ok, ok_data
from app.db.session import get_db
from app.modules.login import login_service
from app.modules.system import auth_service, tenant_service

router = APIRouter()


class ReqLoginDto(BaseModel):
    username: str
    password: str
    code: Optional[str] = None
    uuid: Optional[str] = None
    tenantId: Optional[int] = None


# 提取请求 IP 与 UA（对齐 SharedService.getReqIP）
def _req_info(request: Request) -> dict:
    xff = request.headers.get("x-forwarded-for")
    if xff:
        ip = xff.split(",")[0].strip()
    else:
        ip = request.client.host if request.client else ""
    return {"ip": ip.replace("::ffff:", ""), "user_agent": request.headers.get("user-agent") or ""}


@router.get("/captchaImage")
async def captcha_image():
    return ok(await login_service.create_image_captcha())


@router.get("/check-captcha-required")
async def check_captcha_required(request: Request):
    return ok_data(await auth_service.check_captcha_required(_req_info(request)["ip"]))


@router.post("/login")
async def login(body: ReqLoginDto, request: Request, db: AsyncSession = Depends(get_db)):
    req_info = _req_info(request)
    ip = req_info["ip"]
    try:
        # 多租户开启：登录必须带合法租户号（中间件从 tenant-id 头注入，兜底取 body.tenantId）
        if tenant_context.is_enabled():
            tid = tenant_context.get_tenant_id()
            if tid is None and body.tenantId is not None:
                tenant_context.set_tenant_id(body.tenantId)
                tid = body.tenantId
            if tid is None:
                raise biz_error("TENANT_MISSING")
            await tenant_service.valid_tenant(db, tid)
        # 失败次数 >= 3 强制验证码
        if await auth_service.check_captcha_required(ip):
            await auth_service.check_img_captcha(body.uuid, body.code)
        # 账号密码校验（失败累加限流次数）
        try:
            user = await auth_service.validate_user(db, body.username, body.password)
        except ApiException:
            await auth_service.increment_login_attempts(ip)
            raise
    except ApiException as e:
        await login_service.add_logininfor(db, req_info, e.msg, 0, body.username, None, status="1")
        raise
    result = await login_service.issue_token(db, user, req_info)
    return ok(result)


@router.post("/logout")
async def logout(request: Request):
    auth = request.headers.get("authorization")
    if auth and auth.startswith("Bearer "):
        await login_service.logout(auth[7:])
    return ok()


@router.post("/session/heartbeat")
async def session_heartbeat(request: Request, user: dict = Depends(get_current_user)):
    return ok_data(request.state.session)


@router.get("/getInfo")
async def get_info(user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    return ok(await login_service.get_info(db, user["userId"]))


@router.get("/getRouters")
async def get_routers(user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    return ok_data(await login_service.get_router_by_user(db, user["userId"]))
