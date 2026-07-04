# API 日志定时清理：对齐 NestJS api_log_cleanup.job（@Cron + 分布式锁）
# 按保留天数删过期访问/错误日志；多 worker 用 lock:job:apiLogCleanup 互斥，只一个执行
import asyncio
from datetime import timedelta

from sqlalchemy import delete

from app.core.config import settings
from app.core.redis_keys import JobLockKeys, JobLockTTL
from app.db.session import SessionFactory
from app.infra.redis import redis
from app.libs import utc_now
from app.log import get_logger
from app.modules.infra.api_log.api_log_entities import ApiAccessLog, ApiErrorLog

logger = get_logger("api_log_cleanup")

_CHECK_INTERVAL = 60  # 每分钟检查一次，对齐 NestJS 每天 18:00 UTC 这一分钟触发
_task: asyncio.Task | None = None


async def _run_once() -> None:
    if utc_now().strftime("%H:%M") != "18:00":
        return
    # 分布式锁：多 worker 同窗口只一个执行（幂等删除，重复执行无副作用）
    locked = await redis.set(JobLockKeys.api_log_cleanup, "1", px=JobLockTTL.API_LOG_CLEANUP_MS, nx=True)
    if not locked:
        return
    now = utc_now()
    async with SessionFactory() as session:
        if settings.api_access_log_retention_days > 0:
            cutoff = now - timedelta(days=settings.api_access_log_retention_days)
            await session.execute(delete(ApiAccessLog).where(ApiAccessLog.create_time < cutoff))
        if settings.api_error_log_retention_days > 0:
            cutoff = now - timedelta(days=settings.api_error_log_retention_days)
            await session.execute(delete(ApiErrorLog).where(ApiErrorLog.create_time < cutoff))
        await session.commit()


async def _loop() -> None:
    while True:
        await asyncio.sleep(_CHECK_INTERVAL)
        try:
            await _run_once()
        except Exception:
            logger.exception("清理失败")


async def start() -> None:
    global _task
    _task = asyncio.create_task(_loop())


async def stop() -> None:
    if _task:
        _task.cancel()
