"""代理域的租户查询与引用归属校验。"""
from sqlalchemy import and_, or_, select

from app.common.error_code import biz_error
from app.core import tenant_context


def config_owner() -> int:
    return tenant_context.get_required_tenant_id() if tenant_context.is_enabled() else 0


def config_query(model, key: str):
    return select(model).where(model.tenant_id == config_owner(), model.config_key == key)


def scoped(stmt, model, *, shared_builtin: bool = False):
    if not tenant_context.is_enabled() or tenant_context.is_ignore():
        return stmt
    own = model.tenant_id == tenant_context.get_required_tenant_id()
    if shared_builtin:
        own = or_(own, and_(model.tenant_id == 0, model.is_builtin == 1))
    return stmt.where(own)


async def require_owned(db, model, row_id: int, *, shared_builtin: bool = False):
    stmt = scoped(select(model).where(model.id == row_id), model, shared_builtin=shared_builtin)
    row = (await db.execute(stmt)).scalar_one_or_none()
    if row is None:
        raise biz_error("NOT_FOUND")
    return row


async def require_ids(db, model, row_ids: list[int]) -> None:
    unique = set(row_ids)
    if not unique:
        return
    stmt = scoped(select(model.id).where(model.id.in_(unique)), model)
    owned = set((await db.execute(stmt)).scalars().all())
    if owned != unique:
        raise biz_error("NOT_FOUND")


async def validate_references(db, dto: dict) -> None:
    from .proxy_entities import Proxy, TlsFingerprintProfile

    if dto.get("backupProxyId"):
        await require_owned(db, Proxy, dto["backupProxyId"])
    profile_id = (dto.get("transportConfig") or {}).get("tlsFingerprintProfileId")
    if profile_id and profile_id > 0:
        await require_owned(db, TlsFingerprintProfile, profile_id, shared_builtin=True)
