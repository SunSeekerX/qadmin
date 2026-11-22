<?php

namespace app\biz\proxy_pool;

use support\Db;
use app\modules\system\i18n\BizErrors;
use app\modules\system\tenant\TenantContext;

// 代理域的租户查询和引用归属；系统内置 TLS 模板仅共享读取。
class ProxyTenant
{
    public static function id(): int
    {
        return TenantContext::isEnabled() ? TenantContext::getRequiredTenantId() : 0;
    }

    public static function table(string $table, bool $sharedBuiltin = false)
    {
        $query = Db::table($table);
        $ignore = TenantContext::isIgnore() && TenantContext::getTenantId() === null;
        if ($table === 'biz_proxy_config' && !TenantContext::isEnabled() && !$ignore) {
            return $query->where('tenant_id', 0);
        }
        if (!TenantContext::isEnabled() || $ignore) {
            return $query;
        }
        $tenantId = self::id();
        if ($sharedBuiltin) {
            return $query->where(function ($q) use ($tenantId) {
                $q->where('tenant_id', $tenantId)->orWhere(function ($builtin) {
                    $builtin->where('tenant_id', 0)->where('is_builtin', 1);
                });
            });
        }
        return $query->where('tenant_id', $tenantId);
    }

    public static function requireOwned(string $table, int $id, bool $sharedBuiltin = false): object
    {
        $row = self::table($table, $sharedBuiltin)->where('id', $id)->first();
        if (!$row) {
            throw BizErrors::bizError('NOT_FOUND');
        }
        return $row;
    }

    public static function requireIds(string $table, array $ids): void
    {
        $ids = array_values(array_unique(array_map('intval', $ids)));
        if ($ids && (int) self::table($table)->whereIn('id', $ids)->count() !== count($ids)) {
            throw BizErrors::bizError('NOT_FOUND');
        }
    }

    public static function validateReferences(array $dto): void
    {
        if (!empty($dto['backupProxyId'])) {
            self::requireOwned('biz_proxy', (int) $dto['backupProxyId']);
        }
        $profileId = (int) ($dto['transportConfig']['tlsFingerprintProfileId'] ?? 0);
        if ($profileId > 0) {
            self::requireOwned('biz_tls_fingerprint_profile', $profileId, true);
        }
    }
}
