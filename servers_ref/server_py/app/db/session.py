# 异步数据库引擎与会话工厂（asyncmy 驱动）
from collections.abc import AsyncIterator

from sqlalchemy.ext.asyncio import AsyncSession, async_sessionmaker, create_async_engine
from asyncmy.constants import CLIENT

from app.core.config import settings

# clientFoundRows: UPDATE 返回 matched rows 而非 changed rows，对齐 NestJS mysql2 默认 CLIENT_FOUND_ROWS 语义
# 否则"写入值与现存值相同"会得到 affected=0 被存在性判断误判为 404
# asyncmy 走 PyMySQL 风格的 client_flag 位标志（不认 client_found_rows 关键字）
engine = create_async_engine(
    settings.db_dsn,
    echo=settings.db_echo,
    pool_size=settings.db_pool_size,
    max_overflow=settings.db_max_overflow,
    pool_pre_ping=True,
    pool_recycle=3600,
    connect_args={"client_flag": CLIENT.FOUND_ROWS},
)

SessionFactory = async_sessionmaker(engine, class_=AsyncSession, expire_on_commit=False)


# FastAPI 依赖：每请求一个会话
# 成功即提交、异常即回滚：统一在会话边界兜底事务，防止 service 只 flush 不 commit 时写入被静默回滚
# service 内已有的显式 commit 仍兼容（提交后无 pending，这里再 commit 为 no-op）
async def get_db() -> AsyncIterator[AsyncSession]:
    async with SessionFactory() as session:
        try:
            yield session
            await session.commit()
        except Exception:
            await session.rollback()
            raise
