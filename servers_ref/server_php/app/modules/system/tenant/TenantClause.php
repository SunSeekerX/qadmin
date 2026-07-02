<?php

namespace app\modules\system\tenant;

// 租户过滤 helper，对齐 NestJS tenant_repository.ts（applyTenant/tenantWhere）/ server_py tenant_clause
// 多租户关闭或忽略上下文时全部退化为 no-op，service 不需感知开关——查询照常加，关闭时返回 null/不动 query
//
// 隔离表（sys_user/sys_role/sys_dept/sys_post/sys_notice）在共享 init.sql 已带 tenant_id 列（int default 0）。
// 仍靠 Env::tenantEnable() 门控：关闭时不追加 tenant_id 条件，退化为单租户（全部归系统租户 0）
class TenantClause
{
    // 当前是否生效：开启 + 未忽略 + 上下文有租户号
    private static function active(): bool
    {
        return TenantContext::isEnabled()
            && !TenantContext::isIgnore()
            && TenantContext::getTenantId() !== null;
    }

    // 返回 ['tenant_id' => 当前租户号] 供 ->where([...]) 展开；no-op 时返回 null
    // 用法：if ($c = TenantClause::filter()) { $q->where($c); }
    public static function filter(): ?array
    {
        return self::active() ? ['tenant_id' => TenantContext::getTenantId()] : null;
    }

    // 给 query builder 追加 tenant_id 条件（带 alias 时用 alias.tenant_id）；no-op 时不动 query
    // 用法：TenantClause::apply($q); 或 TenantClause::apply($q, 'user');
    public static function apply($query, ?string $alias = null): void
    {
        if (!self::active()) {
            return;
        }
        $column = $alias === null ? 'tenant_id' : $alias . '.tenant_id';
        $query->where($column, TenantContext::getTenantId());
    }

    // 写入时要落库的 tenant_id；no-op 时返回 null（调用方据此决定是否写该列）
    // 用法：$row = TenantClause::stamp($row);
    public static function stamp(array $row): array
    {
        if (self::active()) {
            $row['tenant_id'] = TenantContext::getTenantId();
        }
        return $row;
    }
}
