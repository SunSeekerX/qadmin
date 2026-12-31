# 鉴权服务：密码校验 / token 校验 / 验证码 / 登录失败限流（对齐 NestJS AuthService）
import time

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


_SLIDE_SESSION = """
if redis.call('GET', KEYS[1]) ~= ARGV[1] or redis.call('GET', KEYS[2]) ~= ARGV[2] then return -2 end
local ttl = redis.call('TTL', KEYS[1])
local target = tonumber(ARGV[3])
if ttl <= 0 or ttl >= target then return ttl end
redis.call('EXPIRE', KEYS[1], target)
redis.call('EXPIRE', KEYS[3], target)
for i = 4, #KEYS do
  local life = redis.call('TTL', KEYS[i])
  if life >= 0 and life < target then redis.call('EXPIRE', KEYS[i], target) end
end
return target
"""


async def validate_token(db, payload: dict, token: str) -> tuple[int, dict]:
    user_id, pv = payload["userId"], payload["pv"]
    idle, sid = payload.get("idle", 0), payload.get("sid", "")
    if not payload.get("exp") or payload.get("type"):
        raise biz_error("SESSION_EXPIRED")
    key = AdminKeys.token(user_id)
    version = AdminKeys.version(user_id)
    other = AdminKeys.session_token(user_id, sid) if idle > 0 else AdminKeys.tokens(user_id)
    pipe = redis.pipeline()
    pipe.get(key).ttl(key).get(version)
    if idle > 0:
        pipe.get(other)
    else:
        pipe.sismember(other, token)
    pipe.ttl(other)
    single, ttl, stored, alternate, other_ttl = await pipe.execute()
    if single != token:
        valid = alternate == token if idle > 0 else alternate
        if not valid:
            raise biz_error("SESSION_EXPIRED")
        key, ttl = other, other_ttl
    if ttl == -2:
        raise biz_error("SESSION_EXPIRED")
    if stored != str(pv):
        raise biz_error("USER_INFO_CHANGED")
    auth_row = await user_service.find_auth_row(db, user_id)
    if not auth_row or auth_row["delFlag"] != "0":
        raise biz_error("USER_NOT_EXIST")
    if auth_row["status"] != "0":
        raise biz_error("USER_DISABLED")
    if auth_row["tenantId"] != payload.get("tenantId", 0):
        raise biz_error("TENANT_CHANGED")

    now = int(time.time())
    maximum = payload["exp"]
    if now >= maximum:
        raise biz_error("SESSION_EXPIRED")
    step = max(1, idle // 4) if idle <= 60 else min(3600, max(30, idle // 24))
    target = min(idle, maximum - now)
    if 0 < ttl < target and ttl <= idle - step:
        keys = (key, version, AdminKeys.online_session(user_id, sid), *AdminKeys.profile(user_id))
        ttl = await redis.eval(_SLIDE_SESSION, len(keys), *keys, token, pv, target)
        if ttl < 0:
            raise biz_error("SESSION_EXPIRED")
    expires = min(maximum, now + ttl) if ttl >= 0 else maximum
    return auth_row["tenantId"], {"idleExpireAt": expires * 1000, "maxExpireAt": maximum * 1000}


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
