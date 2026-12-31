# 登录服务：发令牌 / getInfo / 构路由 / 登出 / 登录日志（对齐 NestJS LoginService + LogService.addLogininfor）
import json
from uuid import uuid4

from sqlalchemy import select

from app.common.captcha import create_math_captcha
from app.common.error_code import biz_error
from app.core import tenant_context
from app.core.config import settings
from app.core.redis_keys import AdminKeys, CaptchaKeys, SysRedisKeyTTL, clear_user_sessions, revoke_admin_session
from app.core.security import generate_token, parse_token_ignore_expiry
from app.infra.redis import redis
from app.libs import utc_now
from app.log import get_logger
from app.modules.monitor.entities import Logininfor
from app.modules.system import auth_service, menu_service, user_service
from app.modules.system.entities import Dept

logger = get_logger("login")

# 版本号原子写：SET NX + GET，保证首次写 1、后续读不覆盖
_VERSION_LUA = "redis.call('SET', KEYS[1], ARGV[1], 'NX'); return redis.call('GET', KEYS[1])"


# 图片验证码
async def create_image_captcha() -> dict:
    svg, answer = create_math_captcha()
    uuid = uuid4().hex
    await redis.set(CaptchaKeys.img(uuid), answer, ex=SysRedisKeyTTL.CAPTCHA)
    return {"img": svg, "uuid": uuid}


# 发放登录令牌（账号密码登录共用）
async def issue_token(db, user, req_info: dict) -> dict:
    await auth_service.reset_login_attempts(req_info["ip"])
    session_id = uuid4().hex[:12]
    tenant_id = tenant_context.get_required_tenant_id()

    current_version = int(await redis.eval(_VERSION_LUA, 1, AdminKeys.version(user.user_id), "1"))
    multi = bool(user.allow_multi_session) or settings.is_demo_env
    await get_info(db, user.user_id)
    if multi:
        key = AdminKeys.session_token(user.user_id, session_id)
    else:
        await clear_user_sessions(user.user_id)
        key = AdminKeys.token(user.user_id)
    jwt_sign = generate_token(user.user_id, current_version, session_id, tenant_id)
    await redis.set(key, jwt_sign, ex=settings.session_idle_seconds)
    await add_logininfor(db, req_info, "登录成功", user.user_id, user.user_name, user.dept_id, session_id, jwt_sign, "0")
    return {"token": jwt_sign}


_CACHE_PROFILE = """
local ttl = tonumber(ARGV[1])
for i = 1, #KEYS do
  redis.call('SET', KEYS[i], ARGV[i+1], 'EX', math.max(ttl, redis.call('TTL', KEYS[i])))
end
return 1
"""


# 获取用户信息 + 写权限缓存（按 userId 忽略租户读本人）
async def get_info(db, user_id: int) -> dict:
    with tenant_context.ignore():
        user = await user_service.find_one_user_all_by_id(db, user_id)
    if not user:
        raise biz_error("USER_INFO_CHANGED")
    dept_id = user["dept"]["deptId"] if user["dept"] else ""
    dept_name = user["dept"]["deptName"] if user["dept"] else ""
    role_keys = [r["roleKey"] for r in user["roles"]]
    if not role_keys:
        permissions: list[str] = []
    elif "admin" in role_keys:
        permissions = ["*:*:*"]
    else:
        permissions = await menu_service.get_all_permissions_by_roles(db, [r["roleId"] for r in user["roles"]])

    keys = AdminKeys.profile(user_id)
    await redis.eval(
        _CACHE_PROFILE, len(keys), *keys, settings.session_idle_seconds,
        user["userName"], user["nickName"], str(dept_id), dept_name,
        json.dumps(permissions), json.dumps(role_keys), json.dumps(user["roles"]),
    )
    return {"permissions": permissions, "roles": role_keys, "user": user}


# 当前用户菜单路由（按 userId 忽略租户读本人）
async def get_router_by_user(db, user_id: int) -> list[dict]:
    with tenant_context.ignore():
        user = await user_service.find_one_user_all_by_id(db, user_id)
    if not user:
        return []
    role_keys = [r["roleKey"] for r in user["roles"]]
    is_admin = "admin" in role_keys
    role_ids = [r["roleId"] for r in user["roles"]]
    if not is_admin and not role_ids:
        return []
    return await menu_service.get_menu_list(db, is_admin, role_ids)


# 退出登录：移除 token（单/多会话）+ 清当前 token 对应在线会话
async def logout(token: str) -> None:
    try:
        payload = parse_token_ignore_expiry(token)
    except Exception:
        logger.warning("登出时解析 token 失败，忽略")
        return
    await revoke_admin_session(payload["userId"], payload.get("sid", ""), token)


# 写登录日志 + 在线会话（成功才写在线）
async def add_logininfor(db, req_info, msg, user_id, user_name, dept_id, session_id=None, jwt_token=None, status="0"):
    ip = req_info["ip"]
    browser, os_name = _parse_ua(req_info.get("user_agent") or "")
    location = _get_location(ip)
    login_time_str = utc_now().strftime("%Y-%m-%dT%H:%M:%S")

    row = Logininfor(
        user_name=user_name or "", ipaddr=ip, login_location=location, browser=browser, os=os_name,
        status=status, msg=msg, login_time=utc_now(),
    )
    db.add(row)
    await db.commit()

    if status != "0":
        return
    dept_name = ""
    if dept_id is not None:
        dr = (await db.execute(select(Dept.dept_name).where(Dept.dept_id == dept_id))).first()
        if dr:
            dept_name = dr.dept_name
    online_key = AdminKeys.online_session(user_id, session_id) if session_id else AdminKeys.online(user_id)
    online = {
        "userName": user_name, "ipaddr": ip, "loginLocation": location, "browser": browser, "os": os_name,
        "status": status, "msg": msg, "loginTime": login_time_str, "tokenId": online_key, "deptName": dept_name,
        "sessionId": session_id, "jwtToken": jwt_token,
    }
    await redis.set(online_key, json.dumps(online, ensure_ascii=False), ex=settings.session_idle_seconds)


def _parse_ua(ua: str) -> tuple[str, str]:
    u = ua.lower()
    if "edg" in u:
        browser = "Edge"
    elif "chrome" in u:
        browser = "Chrome"
    elif "firefox" in u:
        browser = "Firefox"
    elif "safari" in u:
        browser = "Safari"
    else:
        browser = "Unknown"
    if "windows" in u:
        os_name = "Windows"
    elif "mac os" in u or "macintosh" in u:
        os_name = "Mac OS"
    elif "android" in u:
        os_name = "Android"
    elif "iphone" in u or "ios" in u:
        os_name = "iOS"
    elif "linux" in u:
        os_name = "Linux"
    else:
        os_name = "Unknown"
    return browser, os_name


def _get_location(ip: str) -> str:
    if ip in ("", "127.0.0.1", "localhost", "::1") or ip.startswith(("10.", "192.168.", "172.")):
        return "内网IP"
    return "未知"
