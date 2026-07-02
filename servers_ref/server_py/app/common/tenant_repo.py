# 租户过滤 helper：对齐 NestJS tenant_repository（applyTenant/tenantWhere）
# 返回租户过滤条件供 select().where() 使用；不需要过滤时返回 None
from app.core import tenant_context


def tenant_clause(model):
    if tenant_context.is_ignore() or not tenant_context.is_enabled():
        return None
    tid = tenant_context.get_tenant_id()
    if tid is None:
        return None
    return model.tenant_id == tid
