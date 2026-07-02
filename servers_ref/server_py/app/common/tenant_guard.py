# 租户读取安全网：对齐 NestJS TenantSubscriber.afterLoad
# 加载到的隔离实体若 tenant_id 与当前上下文不符直接抛 403（fail-closed）
# 弥补 service 漏写 tenant_clause 时越界数据静默泄漏；忽略上下文(ignore)/无上下文/部分列查询(无 tenant_id)时跳过
from sqlalchemy import event

from app.core import tenant_context
from app.core.response import ApiException
from app.db.base import TenantBaseEntity


def _check(target, _context) -> None:
    if tenant_context.is_ignore() or not tenant_context.is_enabled():
        return
    ctx_tenant_id = tenant_context.get_tenant_id()
    if ctx_tenant_id is None:
        return
    tid = getattr(target, "tenant_id", None)
    if tid is None:
        return
    if tid != ctx_tenant_id:
        raise ApiException(f"租户数据越界（期望租户 {ctx_tenant_id}，实际 {tid}）", 403)


# 给所有继承 TenantBaseEntity 的映射类注册 load 事件（在所有实体 import 完成后调用）
def register_tenant_guard() -> None:
    for mapped_cls in TenantBaseEntity.__subclasses__():
        if not event.contains(mapped_cls, "load", _check):
            event.listen(mapped_cls, "load", _check)
