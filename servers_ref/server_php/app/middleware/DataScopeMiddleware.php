<?php

namespace app\middleware;

use Webman\MiddlewareInterface;
use Webman\Http\Request;
use Webman\Http\Response;
use support\Redis;
use app\common\RedisKeys;
use app\common\ApiException;
use app\common\RouteAttr;
use app\common\attributes\DataScope;

// 数据权限：按角色 dataScope 生成 SQL 片段写入 request->dataScope，对齐 NestJS DataScopeInterceptor
// scope: 1 全部 2 自定义 3 本部门 4 本部门及以下 5 仅本人。admin 角色不限制（请求 dataScope=null）
class DataScopeMiddleware implements MiddlewareInterface
{
    public function process(Request $request, callable $handler): Response
    {
        if (!$request->controller) {
            return $handler($request);
        }
        $attr = RouteAttr::get($request, DataScope::class);
        if (!$attr) {
            return $handler($request);
        }
        // alias 白名单防 SQL 注入
        if (!preg_match('/^[a-z][a-z0-9_]*$/i', $attr->deptAlias) || !preg_match('/^[a-z][a-z0-9_]*$/i', $attr->userAlias)) {
            throw new ApiException('非法参数', 400);
        }
        $userId = $request->userId;
        $rolesRaw = Redis::get(RedisKeys::adminRoles($userId));
        if ($rolesRaw === null) {
            throw new ApiException('登录状态已过期', 401);
        }
        $roles = json_decode($rolesRaw, true) ?: [];
        $roleKeys = array_column($roles, 'roleKey');
        // admin 全数据权限（与 NestJS 字面实现略有出入：此处取「admin 看全部」的正确语义）
        if (in_array('admin', $roleKeys, true)) {
            $request->dataScope = null;
            return $handler($request);
        }
        $deptIdRaw = Redis::get(RedisKeys::adminDeptId($userId));
        if ($deptIdRaw === null) {
            throw new ApiException('登录状态已过期', 401);
        }
        $deptId = is_numeric($deptIdRaw) ? (int) $deptIdRaw : null;
        $da = $attr->deptAlias;
        $ua = $attr->userAlias;
        $sql = '';
        foreach ($roles as $role) {
            $ds = $role['dataScope'] ?? '1';
            $roleId = (int) ($role['roleId'] ?? 0);
            if ($ds === '1') {
                $request->dataScope = null;
                return $handler($request);
            }
            if ($ds === '2') {
                $sql .= " OR {$da}.dept_id IN ( SELECT dept_id FROM sys_role_dept WHERE role_id = {$roleId} )";
            } elseif ($ds === '3') {
                $sql .= $deptId !== null ? " OR {$da}.dept_id = {$deptId}" : " OR {$ua}.user_id = {$userId}";
            } elseif ($ds === '4') {
                $sql .= $deptId !== null ? " OR {$da}.dept_id IN ( SELECT dept_id FROM sys_dept WHERE concat('.',mpath) like '%.{$deptId}.%')" : " OR {$ua}.user_id = {$userId}";
            } elseif ($ds === '5') {
                $sql .= " OR {$ua}.user_id = {$userId}";
            }
        }
        // fail-closed：无任何规则则只看本人
        if ($sql === '') {
            $sql = " OR {$ua}.user_id = {$userId}";
        }
        $request->dataScope = '(' . substr($sql, 4) . ')';
        return $handler($request);
    }
}
