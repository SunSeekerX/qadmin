<?php

namespace app\middleware;

use Webman\MiddlewareInterface;
use Webman\Http\Request;
use Webman\Http\Response;
use app\common\Jwt;
use app\common\ApiException;
use app\common\RouteAttr;
use app\common\attributes\PublicRoute;
use app\modules\login\AuthService;

// JWT 鉴权，对齐 NestJS JwtAuthGuard + JwtStrategy。闭包路由或 #[PublicRoute] 放行
class AuthMiddleware implements MiddlewareInterface
{
    public function process(Request $request, callable $handler): Response
    {
        if (!$request->controller || RouteAttr::has($request, PublicRoute::class)) {
            return $handler($request);
        }
        $auth = $request->header('authorization');
        if (!$auth || !str_starts_with($auth, 'Bearer ')) {
            throw new ApiException('登录状态已过期', 401);
        }
        $token = substr($auth, 7);
        try {
            $payload = Jwt::parse($token);
        } catch (\Throwable) {
            throw new ApiException('登录状态已过期', 401);
        }
        $userId = (int) $payload['userId'];
        $pv = (int) $payload['pv'];
        $tokenTenant = (int) ($payload['tenantId'] ?? 0);
        $request->userId = $userId;
        $request->tenantId = AuthService::validateToken($userId, $pv, $token, $tokenTenant);
        return $handler($request);
    }
}
