# 租户上下文：对齐 NestJS tenant_context.ts（AsyncLocalStorage），Python 用 contextvars 贯穿异步链路
from contextlib import contextmanager
from contextvars import ContextVar
from typing import Optional

from app.core.config import settings

# store 结构：{"tenantId": int|None, "ignore": bool}
_store: ContextVar[Optional[dict]] = ContextVar("tenant_store", default=None)


# 多租户是否开启（关闭时全部退化为系统租户 0，不做隔离）
def is_enabled() -> bool:
    return settings.tenant_enable


def get_tenant_id() -> Optional[int]:
    store = _store.get()
    return store["tenantId"] if store else None


def get_required_tenant_id() -> int:
    store = _store.get()
    if not store or store.get("tenantId") is None:
        raise RuntimeError("租户上下文不存在租户编号")
    return store["tenantId"]


def has_store() -> bool:
    return _store.get() is not None


# 供 JWT 鉴权回填租户号（mutate 当前 store，整条异步链路可见）
def set_tenant_id(tenant_id: int) -> None:
    store = _store.get()
    if store is not None:
        store["tenantId"] = tenant_id


def is_ignore() -> bool:
    store = _store.get()
    return bool(store and store.get("ignore"))


def set_ignore(value: bool) -> None:
    store = _store.get()
    if store is not None:
        store["ignore"] = value


# 建立一个可变 store 并进入（中间件用，header 缺失也建立供后续回填）
@contextmanager
def with_store(tenant_id: Optional[int]):
    token = _store.set({"tenantId": tenant_id, "ignore": False})
    try:
        yield
    finally:
        _store.reset(token)


# 忽略租户过滤执行（等价 runIgnore），保留原 tenantId
@contextmanager
def ignore():
    cur = _store.get()
    tenant_id = cur["tenantId"] if cur else None
    token = _store.set({"tenantId": tenant_id, "ignore": True})
    try:
        yield
    finally:
        _store.reset(token)
