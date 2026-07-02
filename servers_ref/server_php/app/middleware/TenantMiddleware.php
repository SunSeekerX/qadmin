<?php

namespace app\middleware;

use Webman\MiddlewareInterface;
use Webman\Http\Request;
use Webman\Http\Response;
use app\common\RouteAttr;
use app\common\attributes\TenantIgnore;
use app\modules\system\tenant\TenantContext;

// 租户上下文中间件，对齐 NestJS TenantMiddleware，挂在 AuthMiddleware 之后
// AuthMiddleware 已用 DB 真实租户回绑 request->tenantId（不信任 JWT payload），此处写入 TenantContext
// 常驻 worker 每请求串行：入口建 store，finally 清空，杜绝跨请求泄漏
class TenantMiddleware implements MiddlewareInterface
{
    public function process(Request $request, callable $handler): Response
    {
        // 多租户关闭：统一落系统租户 0 并忽略过滤，整站退化为单租户
        if (!TenantContext::isEnabled()) {
            TenantContext::setStore(0);
            TenantContext::setIgnore(true);
            try {
                return $handler($request);
            } finally {
                TenantContext::clear();
            }
        }

        // 闭包路由 / #[TenantIgnore]（如 tenant、tenant_package 自身管理）：建 store 但忽略过滤
        $ignore = !$request->controller || RouteAttr::has($request, TenantIgnore::class);
        // request->tenantId 由 AuthMiddleware 回绑；公开/闭包路由无鉴权时为 null
        $tenantId = isset($request->tenantId) ? (int) $request->tenantId : null;
        TenantContext::setStore($tenantId);
        if ($ignore) {
            TenantContext::setIgnore(true);
        }
        try {
            return $handler($request);
        } finally {
            TenantContext::clear();
        }
    }
}
