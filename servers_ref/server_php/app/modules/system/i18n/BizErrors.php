<?php

namespace app\modules\system\i18n;

use app\common\ApiException;

// 统一业务错误码注册表（对齐 NestJS common/i18n/error_code.ts、Java BizErrors）
// 注册表 key = 对外语义错误码（写入信封 errCode 字段，语言无关，客户端可 key off 它）
// def[0] = i18n catalog key（按当前请求语言渲染 msg，见 Locales / I18nService::t）
// def[1] = 传给 ApiException 的状态码：500=默认(HTTP 200 / body code 500)；401=会话失效(body code 401，前端触发重新登录)；其余按 HTTP 语义
//
// [人工决策-2026-06-14 18:09:40] i18n 错误码路线对齐 NestJS：信封 errCode=语义码，注册表映射语义码→catalog key+status
class BizErrors
{
    // 注册新错误码：加一行，并在 Locales 各语言包补齐 catalog key
    // [catalog key, status]
    private static function registry(): array
    {
        return [
            // 登录流程（默认状态码：HTTP 200 / body code 500）
            'CAPTCHA_ERROR' => ['captcha.error', 500],
            'USER_PASSWORD_ERROR' => ['user.password_error', 500],
            'TENANT_MISSING' => ['tenant.missing', 500],
            // 会话/令牌校验失败（body code 401，前端触发重新登录）
            'SESSION_EXPIRED' => ['common.unauthorized', 401],
            'USER_INFO_CHANGED' => ['user.info_changed', 401],
            'USER_NOT_EXIST' => ['user.not_exist_or_deleted', 401],
            'USER_DISABLED' => ['user.disabled', 401],
            'TENANT_CHANGED' => ['tenant.changed', 401],
            // 通用
            'FORBIDDEN' => ['common.forbidden', 403],
            'NOT_FOUND' => ['common.not_found', 500],
            'VALIDATION_FAILED' => ['common.validation_failed', 400],
            // 租户校验（认证链路 validTenant：不存在/停用/过期拒绝登录 → 403；disabled/expired 文案带 {name} 占位）
            'TENANT_NOT_EXIST' => ['tenant.not_exist', 403],
            'TENANT_DISABLED' => ['tenant.disabled', 403],
            'TENANT_EXPIRED' => ['tenant.expired', 403],
        ];
    }

    // 抛业务异常：errCode = 对外语义码，msg 按当前请求语言渲染（对齐 NestJS bizError）
    // $args 用于 {name}/{property} 占位替换
    public static function bizError(string $code, ?array $args = null): ApiException
    {
        $def = self::registry()[$code] ?? null;
        if ($def === null) {
            throw new \InvalidArgumentException("未注册的业务错误码: {$code}");
        }
        [$key, $status] = $def;
        $msg = I18nService::t($key, $args);
        return new ApiException($msg, $status, $code);
    }
}
