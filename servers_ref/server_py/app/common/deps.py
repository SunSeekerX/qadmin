# FastAPI 依赖：JWT 鉴权（对齐 NestJS JwtAuthGuard + JwtStrategy）
# 解析 Bearer token -> 校验(单/多会话+版本+真实租户回绑) -> 回填租户上下文 -> 返回 {userId, tenantId}
import json

from fastapi import Depends, Request
from sqlalchemy.ext.asyncio import AsyncSession

from app.core import tenant_context
from app.core.redis_keys import AdminKeys
from app.core.response import ApiException
from app.core.security import parse_token
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.system import auth_service, tenant_service


async def get_current_user(request: Request, db: AsyncSession = Depends(get_db)) -> dict:
    auth = request.headers.get("authorization")
    if not auth or not auth.startswith("Bearer "):
        raise ApiException("登录状态已过期", 401)
    token = auth[7:]
    try:
        payload = parse_token(token)
    except Exception:
        raise ApiException("登录状态已过期", 401)
    user_id = payload["userId"]
    pv = payload["pv"]
    token_tenant_id = payload.get("tenantId", 0)
    # validateToken 内以 DB 真实租户号重新绑定，不信任 payload 里的 tenantId
    real_tenant_id = await auth_service.validate_token(db, user_id, pv, token, token_tenant_id)
    # 租户安全校验（对齐 NestJS TenantSecurityGuard，多租户开启时生效；关闭时中间件已设 ignore，跳过）
    await _enforce_tenant_security(db, real_tenant_id)
    # 暂存到 request.state，供 RequestLogMiddleware 记录操作人(中间件读不到 contextvar)
    request.state.user_id = user_id
    request.state.tenant_id = real_tenant_id
    return {"userId": user_id, "tenantId": real_tenant_id}


# 租户安全网（对齐 NestJS TenantSecurityGuard）：基于 header(中间件注入) 与 JWT 真实租户号决定上下文
# - 平台超管(租户0)：header 缺失→落系统租户0；header 指定他租户→校验合法后允许跨租户访问
# - 普通租户用户：header 缺失→用真实租户回填；header 与真实租户不一致→403 越权；最后校验租户合法
async def _enforce_tenant_security(db: AsyncSession, real_tenant_id: int) -> None:
    if not tenant_context.is_enabled() or tenant_context.is_ignore():
        return
    header_tenant_id = tenant_context.get_tenant_id()
    if real_tenant_id == 0:
        if header_tenant_id is None:
            tenant_context.set_tenant_id(0)
        elif header_tenant_id != 0:
            await tenant_service.valid_tenant(db, header_tenant_id)
        return
    if header_tenant_id is None:
        tenant_context.set_tenant_id(real_tenant_id)
    elif header_tenant_id != real_tenant_id:
        raise ApiException("无权访问该租户的数据", 403)
    await tenant_service.valid_tenant(db, real_tenant_id)


# 租户忽略依赖（对齐 NestJS @TenantIgnore）：在鉴权前(早于 get_current_user 的 _enforce_tenant_security)设 ignore，
# 让本请求跳过租户合法性校验与行级过滤。挂在 router 级 dependencies，FastAPI 保证其先于端点签名依赖执行。
# 用于租户管理类接口（租户表/套餐表自身不隔离，超管切到停用/过期租户仍需能管理，否则平台侧无法排障）
async def tenant_ignore() -> None:
    tenant_context.set_ignore(True)


# 权限校验依赖工厂（对齐 RolePermissionAuthGuard）：读 Redis 权限缓存，admin 的 *:*:* 旁路
# 用法：dependencies=[Depends(require_perm("system:user:query"))]
def require_perm(*perms: str, logical: str = "OR"):
    async def _dep(user: dict = Depends(get_current_user)) -> dict:
        raw = await redis.get(AdminKeys.permissions(user["userId"]))
        if raw is None:
            raise ApiException("登录状态已过期", 401)
        perm_set = set(json.loads(raw))
        if "*:*:*" in perm_set:
            return user
        hit = any(p in perm_set for p in perms) if logical == "OR" else all(p in perm_set for p in perms)
        if not hit:
            raise ApiException("暂无权限访问，请联系管理员")
        return user

    return _dep


# 角色校验依赖工厂（对齐 @RequiresRoles）：读 Redis 角色缓存，admin 旁路一切
# 用法：dependencies=[Depends(require_roles("admin"))]，用于数据库行浏览等需锁超管的端点
def require_roles(*roles: str, logical: str = "OR"):
    async def _dep(user: dict = Depends(get_current_user)) -> dict:
        raw = await redis.get(AdminKeys.role_keys(user["userId"]))
        if raw is None:
            raise ApiException("登录状态已过期", 401)
        role_set = set(json.loads(raw))
        if "admin" in role_set:
            return user
        hit = any(r in role_set for r in roles) if logical == "OR" else all(r in role_set for r in roles)
        if not hit:
            raise ApiException("暂无权限访问，请联系管理员")
        return user

    return _dep


# 防重复提交依赖工厂（对齐 RepeatSubmitGuard）：同用户+方法+路径+请求体在 interval 秒内拦截
def repeat_submit(interval: int = 5):
    async def _dep(request: Request, user: dict = Depends(get_current_user)) -> None:
        # multipart（文件上传）不读 body：request.body() 会消费流导致 UploadFile 解析报 Stream consumed
        # 对齐 NestJS：guard 读已解析的 request.body，multipart 下按空体参与去重键（仅按 user+method+path 去重）
        content_type = request.headers.get("content-type", "")
        if content_type.startswith("multipart/form-data"):
            body = ""
        else:
            body = (await request.body()).decode("utf-8", "ignore")
        key = f"repeat_submit:{user['userId']}:{request.method}:{request.url.path}"
        locked = await redis.set(key, body, ex=interval, nx=True)
        if locked:
            return
        if (await redis.get(key)) == body:
            raise ApiException("不允许重复提交，请稍候再试")

    return _dep


# 限流依赖工厂（对齐 NestJS @Throttle + RedisThrottlerStorage）：同 IP 在 ttl 秒内超过 limit 次拦截
# 公开端点（如租户自助注册）防滥用，按 IP 计数 INCR + 首次 EXPIRE
def throttle(name: str, limit: int = 5, ttl: int = 60):
    async def _dep(request: Request) -> None:
        xff = request.headers.get("x-forwarded-for")
        ip = (xff.split(",")[0].strip() if xff else (request.client.host if request.client else "")).replace("::ffff:", "")
        key = AdminKeys.throttle(name, ip)
        hits = await redis.incr(key)
        if hits == 1:
            await redis.expire(key, ttl)
        if hits > limit:
            raise ApiException("操作过于频繁，请稍后再试", 429)

    return _dep
