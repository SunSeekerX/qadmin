# Redis 异步客户端（与 Nest/Go/Rust 同实例同 db，decode_responses 返回 str）
from redis.asyncio import Redis

from app.core.config import settings

redis: Redis = Redis(
    host=settings.redis_host,
    port=settings.redis_port,
    db=settings.redis_db,
    password=settings.redis_password,
    decode_responses=True,
)


# 解析 Redis INFO 文本为 dict（跳过空行与 # 注释，按首个冒号切分）
def parse_redis_info(info: str) -> dict[str, str]:
    result: dict[str, str] = {}
    for raw_line in info.splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split(":", 1)
        if len(parts) == 2:
            result[parts[0]] = parts[1]
    return result
