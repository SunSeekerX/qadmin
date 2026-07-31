# 在线用户服务（对齐 NestJS OnlineService）
# 读侧严格读 login_service 写的在线会话 key：qadmin:admin:online:{uid}:{sid}（JSON camelCase）
# 强退按 tokenKey 删该 online key，并撤销其 jwtToken 登录态（单/多会话 token 一并移除）
import json
from datetime import timedelta

from app.core.redis_keys import AdminKeys
from app.infra.redis import redis
from app.libs import utc_now
from app.log import get_logger

logger = get_logger("online")

# 在线会话扫描前缀（含父 key qadmin:admin:online:{uid}，靠 userName 真值过滤排除）
_ONLINE_PREFIX = "qadmin:admin:online:"
_ONLINE_PATTERN = "qadmin:admin:online:*"


# 查询在线用户：SCAN 扫全部在线 key，GET 后解析 JSON，按 ipaddr/userName 子串过滤
async def list_online(ipaddr: str = "", user_name: str = "") -> tuple[list[dict], int]:
    rows: list[dict] = []
    async for key in redis.scan_iter(match=_ONLINE_PATTERN, count=100):
        val = await redis.get(key)
        if not val:
            continue
        try:
            data = json.loads(val)
        except Exception:
            logger.exception("解析在线会话失败")
            continue
        # 只保留含 userName 的真实会话条目（父 key 无此字段，自然排除）
        if not (data and data.get("userName")):
            continue
        if ipaddr and ipaddr not in (data.get("ipaddr") or ""):
            continue
        if user_name and user_name not in (data.get("userName") or ""):
            continue
        # jwtToken 是别人会话的活 bearer token（登录时随 online JSON 落 Redis 供精确强退用），原样回吐
        # 等于任何持 monitor:online:query 的账号都能拿走他人登录态形成会话劫持，读取侧必须剔除
        data.pop("jwtToken", None)
        # 会话剩余有效期：跟随本端逐 key 取值风格补一条 TTL（写入侧 TTL 与 JWT exp 同源）
        # TTL 负值两种：-1 无过期时间；-2 恰在 GET 与 TTL 之间过期，GET 既已拿到值，按 0 表达"即将失效"
        ttl = await redis.ttl(key)
        data["expireSec"] = 0 if ttl == -2 else ttl
        # 格式对齐同记录的 loginTime（UTC 裸串，前端按 UTC 解析后转业务时区）
        data["expireTime"] = (
            (utc_now() + timedelta(seconds=data["expireSec"])).strftime("%Y-%m-%dT%H:%M:%S")
            if data["expireSec"] >= 0
            else ""
        )
        rows.append(data)
    return rows, len(rows)


# 单条强退：只踢指定 session，不影响同用户其他会话
async def force_logout(token_key: str) -> None:
    raw = await redis.get(token_key)
    if not raw:
        return
    try:
        data = json.loads(raw)
    except Exception:
        logger.exception("解析在线会话失败")
        await redis.delete(token_key)
        return

    jwt_token = data.get("jwtToken")
    if jwt_token:
        # 从 admin:online:token: 前缀剥离后首段即 userId
        user_id = token_key.replace(_ONLINE_PREFIX, "").split(":")[0]
        # 单会话 token key 仅在匹配时删除
        single_token = await redis.get(AdminKeys.token(user_id))
        if single_token == jwt_token:
            await redis.delete(AdminKeys.token(user_id))
        # 从多会话 Set 移除该条 token
        await redis.srem(AdminKeys.tokens(user_id), jwt_token)

    # 只删除这条 online key
    await redis.delete(token_key)
