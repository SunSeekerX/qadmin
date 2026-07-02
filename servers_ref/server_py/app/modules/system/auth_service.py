# 鉴权服务：密码校验 / token 校验 / 验证码 / 登录失败限流（对齐 NestJS AuthService）
from app.common.error_code import biz_error
from app.core.redis_keys import AdminKeys, CaptchaKeys, SysRedisKeyTTL
from app.core.security import check_bcrypt
from app.infra.redis import redis
from app.modules.system import user_service


# 账号密码校验（纯 bcrypt）
async def validate_user(db, username: str, password: str):
    user = await user_service.find_one_by_username(db, username)
    if not user:
        raise biz_error("USER_PASSWORD_ERROR")
    if not check_bcrypt(password, user.password):
        raise biz_error("USER_PASSWORD_ERROR")
    return user


# token 校验：单/多会话命中 + 密码版本 + 以 DB 真实租户重新绑定（对齐 NestJS validateToken），返回真实租户号
async def validate_token(db, user_id: int, pv: int, token: str, token_tenant_id: int) -> int:
    single = await redis.get(AdminKeys.token(user_id))
    if single != token:
        is_in = await redis.sismember(AdminKeys.tokens(user_id), token)
        if not is_in:
            raise biz_error("SESSION_EXPIRED")
    stored = await redis.get(AdminKeys.version(user_id))
    if stored is None or pv != int(stored):
        raise biz_error("USER_INFO_CHANGED")
    auth_row = await user_service.find_auth_row(db, user_id)
    if not auth_row or auth_row["delFlag"] != "0":
        raise biz_error("USER_NOT_EXIST")
    if auth_row["status"] != "0":
        raise biz_error("USER_DISABLED")
    if auth_row["tenantId"] != token_tenant_id:
        raise biz_error("TENANT_CHANGED")
    return auth_row["tenantId"]


# 失败次数 >= 3 强制验证码
async def check_captcha_required(ip: str) -> bool:
    attempts = await redis.get(AdminKeys.login_attempts(ip))
    return int(attempts or 0) >= 3


async def check_img_captcha(uuid: str, code: str) -> None:
    result = await redis.get(CaptchaKeys.img(uuid or ""))
    if not result or (code or "").lower() != result.lower():
        raise biz_error("CAPTCHA_ERROR")
    await redis.delete(CaptchaKeys.img(uuid))


async def increment_login_attempts(ip: str) -> None:
    key = AdminKeys.login_attempts(ip)
    await redis.incr(key)
    await redis.expire(key, SysRedisKeyTTL.LOGIN_ATTEMPTS)


async def reset_login_attempts(ip: str) -> None:
    await redis.delete(AdminKeys.login_attempts(ip))
