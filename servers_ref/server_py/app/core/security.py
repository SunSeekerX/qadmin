# 鉴权原语：JWT(HS256) 与密码校验，与 Nest/Go/Rust 互通
import time

from app.core.config import settings
from app.libs import bcrypt, jwt

# JWT payload 与 NestJS Payload 一致：{userId, pv, sid?, tenantId}
ALGORITHM = "HS256"


def generate_token(user_id: int, pv: int, session_id: str, tenant_id: int) -> str:
    now = int(time.time())
    payload = {
        "userId": user_id,
        "pv": pv,
        "sid": session_id,
        "tenantId": tenant_id,
        "iat": now,
        "sat": now,
        "idle": settings.session_idle_seconds,
        "exp": now + settings.session_max_seconds,
    }
    return jwt.encode(payload, settings.jwt_secret, algorithm=ALGORITHM)


# 解析并校验签名/过期；失败抛 jwt 异常由上层处理
def parse_token(token: str) -> dict:
    return jwt.decode(token, settings.jwt_secret, algorithms=[ALGORITHM])


# 容忍纯过期错误（logout 清理已过期 token 的服务端状态用）
def parse_token_ignore_expiry(token: str) -> dict:
    return jwt.decode(token, settings.jwt_secret, algorithms=[ALGORITHM], options={"verify_exp": False})


def check_bcrypt(password: str, hashed: str) -> bool:
    return bcrypt.checkpw(password.encode("utf-8"), hashed.encode("utf-8"))


def hash_bcrypt(password: str) -> str:
    return bcrypt.hashpw(password.encode("utf-8"), bcrypt.gensalt()).decode("utf-8")
