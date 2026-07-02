<?php

namespace app\middleware;

use Webman\MiddlewareInterface;
use Webman\Http\Request;
use Webman\Http\Response;
use support\Redis;
use app\common\RedisKeys;
use app\common\ApiException;
use app\common\Logical;
use app\common\RouteAttr;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\RequiresRoles;

// 角色 + 权限校验，对齐 NestJS RolePermissionAuthGuard。admin 角色 / *:*:* 权限旁路
class PermissionMiddleware implements MiddlewareInterface
{
    public function process(Request $request, callable $handler): Response
    {
        if (!$request->controller) {
            return $handler($request);
        }
        $roleAttr = RouteAttr::get($request, RequiresRoles::class);
        $permAttr = RouteAttr::get($request, RequiresPermissions::class);
        if (!$roleAttr && !$permAttr) {
            return $handler($request);
        }
        $userId = $request->userId;

        if ($roleAttr) {
            $roleSet = $this->readSet(RedisKeys::adminRoleKeys($userId));
            if (!in_array('admin', $roleSet, true) && !$this->match($roleAttr->roles, $roleSet, $roleAttr->logical)) {
                throw new ApiException('暂无权限访问，请联系管理员');
            }
        }
        if ($permAttr) {
            $permSet = $this->readSet(RedisKeys::adminPermissions($userId));
            if (!in_array('*:*:*', $permSet, true) && !$this->match($permAttr->permissions, $permSet, $permAttr->logical)) {
                throw new ApiException('暂无权限访问，请联系管理员');
            }
        }
        return $handler($request);
    }

    private function readSet(string $key): array
    {
        $raw = Redis::get($key);
        if ($raw === null) {
            throw new ApiException('登录状态已过期', 401);
        }
        return json_decode($raw, true) ?: [];
    }

    private function match(array $need, array $owned, int $logical): bool
    {
        return $logical === Logical::OR
            ? (bool) array_intersect($need, $owned)
            : !array_diff($need, $owned);
    }
}
