# 代理健康检查定时任务（对齐 NestJS ProxyHealthService.cronCheckAllProxies）
# 每 2 分钟 tick；config.cronEnabled 开启时抢分布式锁（leader election），抢到才全量检查
# 多 worker 共用同一 Redis，同窗口只一个执行；锁 key 与 NestJS 共用 health_check_lock
import asyncio
import traceback

from app.core.config import settings
from app.core.redis_keys import RELEASE_LOCK_LUA, ProxyPoolKeys
from app.db.session import SessionFactory
from app.infra.redis import redis
from app.infra.worker import WORKER_ID
from app.libs import utc_now

from app.biz.proxy_pool import proxy_health

_CHECK_INTERVAL = 60  # 每分钟检查一次，偶数分钟才真正执行（对齐 NestJS '0 */2 * * * *'）
_task: asyncio.Task | None = None


async def _run_once() -> None:
    now = utc_now()
    # 偶数分钟触发（近似 NestJS 每 2 分钟）
    if now.minute % 2 != 0:
        return
    async with SessionFactory() as session:
        config = await proxy_health.get_config(session)
        if not config.get("cronEnabled"):
            return
        # leader election：唯一 token，TTL 覆盖检查耗时
        token = f"{WORKER_ID}:{now.timestamp()}"
        acquired = await redis.set(ProxyPoolKeys.health_check_lock, token, px=120_000, nx=True)
        if not acquired:
            return
        try:
            await proxy_health._check_all(session)
            await session.commit()
        finally:
            await redis.eval(RELEASE_LOCK_LUA, 1, ProxyPoolKeys.health_check_lock, token)


async def _loop() -> None:
    while True:
        await asyncio.sleep(_CHECK_INTERVAL)
        try:
            await _run_once()
        except Exception as e:
            traceback.print_exc()
            print(f"[proxy_health_cron] 健康检查失败: {e}")


async def start() -> None:
    global _task
    _task = asyncio.create_task(_loop())
    print("[proxy_health_cron] 健康检查调度启动")


async def stop() -> None:
    if _task:
        _task.cancel()
