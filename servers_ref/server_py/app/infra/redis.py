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
