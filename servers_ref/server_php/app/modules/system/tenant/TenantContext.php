<?php

namespace app\modules\system\tenant;

use app\common\Env;

// 租户上下文，对齐 NestJS tenant_context.ts（AsyncLocalStorage）/ server_py contextvars
// Webman 是常驻进程、每请求串行处理一个 handler，无跨请求异步 fan-out，
// 故用「进程内单一 store + 每请求首个中间件重置」即可贯穿本请求；请求结束 clear 防泄漏
//
// store 结构：['tenantId' => int|null, 'ignore' => bool]
// 注意：本基座默认单租户，store.tenantId 多落在 0（系统租户）；启用多租户由 header tenant-id 驱动
class TenantContext
{
    private static ?array $store = null;

    // 多租户是否开启（关闭时整站退化为系统租户 0，不做隔离）
    public static function isEnabled(): bool
    {
        return Env::tenantEnable();
    }

    public static function getTenantId(): ?int
    {
        return self::$store['tenantId'] ?? null;
    }

    // 内部调用需要租户号时用；上下文缺失直接抛（对齐 getRequiredTenantId）
    public static function getRequiredTenantId(): int
    {
        if (self::$store === null || self::$store['tenantId'] === null) {
            throw new \RuntimeException('租户上下文不存在租户编号');
        }
        return self::$store['tenantId'];
    }

    public static function hasStore(): bool
    {
        return self::$store !== null;
    }

    // 供 Guard 回填租户号（mutate 当前 store，本请求后续可见）
    public static function setTenantId(int $tenantId): void
    {
        if (self::$store !== null) {
            self::$store['tenantId'] = $tenantId;
        }
    }

    public static function isIgnore(): bool
    {
        return (bool) (self::$store['ignore'] ?? false);
    }

    public static function setIgnore(bool $value): void
    {
        if (self::$store !== null) {
            self::$store['ignore'] = $value;
        }
    }

    // 建立一个可变 store（中间件入口用，header 缺失也建立供后续回填）
    public static function setStore(?int $tenantId): void
    {
        self::$store = ['tenantId' => $tenantId, 'ignore' => false];
    }

    // 请求结束清理，防止常驻进程跨请求泄漏
    public static function clear(): void
    {
        self::$store = null;
    }

    // 在指定租户上下文内执行（对齐 runWithTenant）：临时切 store，结束还原
    public static function runWithTenant(int $tenantId, callable $fn)
    {
        $prev = self::$store;
        self::$store = ['tenantId' => $tenantId, 'ignore' => false];
        try {
            return $fn();
        } finally {
            self::$store = $prev;
        }
    }

    // 忽略租户过滤执行（对齐 runIgnore），保留当前 tenantId
    public static function runIgnore(callable $fn)
    {
        $prev = self::$store;
        $tenantId = $prev['tenantId'] ?? null;
        self::$store = ['tenantId' => $tenantId, 'ignore' => true];
        try {
            return $fn();
        } finally {
            self::$store = $prev;
        }
    }
}
