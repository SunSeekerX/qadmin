<?php

namespace app\modules\system\role;

use support\Db;
use support\Redis;
use app\common\ApiException;
use app\common\Env;
use app\common\RedisKeys;
use app\common\SessionCache;
use app\modules\system\tenant\TenantClause;
use app\modules\system\tenant\TenantContext;
use app\modules\system\tenant\TenantService;

// 角色服务：静态方法 + Db 查询构造器，代码内做关联（无 ORM 关系）。逐行对齐 NestJS RoleService
// 表名为无前缀 role；关联表 TypeORM 风格：sys_role_menu / sys_role_dept / sys_user_role
// 隔离表：读写经 TenantClause 加 tenant_id 过滤/落库（TENANT_ENABLE=false 时全部 no-op，seed 库无该列）
class RoleService
{
    // list() 的 select 列（对齐 NestJS TypeORM select 白名单）
    private const LIST_COLUMNS = ['role_id', 'role_name', 'role_key', 'create_time', 'status', 'role_sort', 'create_by', 'remark'];

    // 超级管理员角色(role_key='admin' 或 role_id=1)是权限锚点(getInfo 特判为 *:*:*)，禁止修改/删除（对齐 NestJS assertNotSuperAdminRole）
    private static function assertNotSuperAdminRole(object $role): void
    {
        if ($role->role_key === 'admin' || (int) $role->role_id === 1) {
            throw new ApiException('超级管理员角色受保护，不允许修改或删除');
        }
    }

    // 超管角色成员不允许经授权接口(selectAll/cancel)增删，防绕过角色锚点保护（对齐 NestJS assertNotSuperAdminRoleId）
    private static function assertNotSuperAdminRoleId(int $roleId): void
    {
        $role = Db::table('sys_role')->where('role_id', $roleId)->first(['role_id', 'role_key']);
        if ($role) {
            self::assertNotSuperAdminRole($role);
        }
    }

    // ========== 新增 / 编辑 ==========

    // 新增或编辑角色：写 role 行 + 重写 sys_role_menu
    public static function addOrUpdate(array $dto): void
    {
        $menuIds = self::intArr($dto['menuIds'] ?? []);
        // 非系统租户建/改角色时，所选菜单必须是本租户套餐菜单子集，防越套餐提权（对齐 NestJS assertMenusInTenantPackage）
        self::assertMenusInTenantPackage($menuIds);
        $now = gmdate('Y-m-d H:i:s');
        $roleId = isset($dto['roleId']) ? (int) $dto['roleId'] : 0;
        $fields = [
            'role_name' => (string) ($dto['roleName'] ?? ''),
            'role_key' => (string) ($dto['roleKey'] ?? ''),
            'role_sort' => (int) ($dto['roleSort'] ?? 0),
            'data_scope' => (string) ($dto['dataScope'] ?? '1'),
            'menu_check_strictly' => self::boolInt($dto['menuCheckStrictly'] ?? true),
            'dept_check_strictly' => self::boolInt($dto['deptCheckStrictly'] ?? true),
            'status' => (string) ($dto['status'] ?? '0'),
            'remark' => (string) ($dto['remark'] ?? ''),
            'update_time' => $now,
            'update_by' => (string) ($dto['updateBy'] ?? ''),
        ];

        if ($roleId) {
            // 编辑：校验角色属于当前租户（findById 已带 tenant 过滤）
            $exist = self::findById($roleId);
            if (!$exist) {
                throw new ApiException('角色不存在或不属于当前租户');
            }
            self::assertNotSuperAdminRole($exist);
            // 编辑：校验 roleKey 在当前租户未删除行唯一，排除自身（否则不改 key 也会撞自己），对齐 NestJS
            $dupQ = Db::table('sys_role')->where('role_key', (string) ($dto['roleKey'] ?? ''))->where('del_flag', '0')->where('role_id', '<>', $roleId);
            TenantClause::apply($dupQ);
            if ($dupQ->first()) {
                throw new ApiException('角色权限字符已存在，请更换');
            }
        } else {
            // 新增：校验 roleKey 在当前租户未删除行唯一（防重复权限字符导致权限判定歧义），对齐 NestJS
            $dupQ = Db::table('sys_role')->where('role_key', (string) ($dto['roleKey'] ?? ''))->where('del_flag', '0');
            TenantClause::apply($dupQ);
            if ($dupQ->first()) {
                throw new ApiException('角色权限字符已存在，请更换');
            }
            // 补创建列 + tenant_id（启用多租户时落当前租户号）
            $fields['create_time'] = $now;
            $fields['create_by'] = (string) ($dto['createBy'] ?? '');
            $fields['del_flag'] = '0';
        }

        // role 行写 + 菜单关联（先清后批量插，等价 NestJS save() 的 diff 行为）包进事务
        Db::transaction(function () use (&$roleId, $fields, $menuIds) {
            if ($roleId) {
                $q = Db::table('sys_role')->where('role_id', $roleId);
                TenantClause::apply($q);
                $q->update($fields);
            } else {
                $roleId = (int) Db::table('sys_role')->insertGetId(TenantClause::stamp($fields));
            }
            Db::table('sys_role_menu')->where('role_id', $roleId)->delete();
            self::batchInsertJunction('sys_role_menu', 'role_id', 'menu_id', $roleId, $menuIds);
        });

        // 编辑角色(菜单/名称等变更)后失效该角色下用户的登录态，使新权限立即生效；新增角色无关联用户
        if (isset($dto['roleId']) && (int) $dto['roleId'] > 0) {
            SessionCache::clearUserSessionCacheBatch(self::findUserIdsByRoleIds([$roleId]));
        }
    }

    // ========== 分页查询 ==========

    // 分页查询角色列表，返回 [rows, total]
    public static function list(array $filters, int $offset, int $limit): array
    {
        $build = function () use ($filters) {
            $q = Db::table('sys_role')->where('del_flag', '0');
            TenantClause::apply($q);
            if (!empty($filters['roleName'])) {
                $q->where('role_name', 'like', '%' . $filters['roleName'] . '%');
            }
            if (!empty($filters['roleKey'])) {
                $q->where('role_key', 'like', '%' . $filters['roleKey'] . '%');
            }
            if (!empty($filters['status'])) {
                $q->where('status', $filters['status']);
            }
            // 业务时区日期范围 → UTC（右闭区间），对齐 NestJS bizDateRangeWhere
            [$lo, $hi] = Env::bizDateRange($filters['beginTime'] ?? null, $filters['endTime'] ?? null);
            if ($lo) {
                $q->where('create_time', '>=', $lo);
            }
            if ($hi) {
                $q->where('create_time', '<=', $hi);
            }
            return $q;
        };

        $total = $build()->count();
        $rows = $build()
            ->orderBy('role_sort', 'asc')
            ->orderBy('create_time', 'asc')
            ->offset($offset)->limit($limit)
            ->get(self::LIST_COLUMNS);

        return [array_map([self::class, 'mapListRow'], $rows->all()), $total];
    }

    // ========== 单条查询 ==========

    // 通过 id 查询（不过滤 del_flag，对齐 NestJS findById）
    public static function findById(int $roleId): ?object
    {
        $q = Db::table('sys_role')->where('role_id', $roleId);
        TenantClause::apply($q);
        return $q->first();
    }

    // 单条详情 VO（隐藏 delFlag/tenantId/updateTime/updateBy）
    public static function detail(int $roleId): ?array
    {
        $r = self::findById($roleId);
        return $r ? self::mapDetail($r) : null;
    }

    // ========== 删除 ==========

    // 软删除：del_flag=2 + update_by；失效该角色下用户登录态（对齐 NestJS）
    public static function delete(array $roleIds, string $userName): void
    {
        $ids = self::intArr($roleIds);
        if (!$ids) {
            return;
        }
        // 超管角色不允许删除（对齐 NestJS：逐个 assertNotSuperAdminRole）
        $targetRoles = Db::table('sys_role')->whereIn('role_id', $ids)->where('del_flag', '0')->get(['role_id', 'role_key'])->all();
        foreach ($targetRoles as $role) {
            self::assertNotSuperAdminRole($role);
        }
        // 删除前先查受影响用户（删除后关联仍在，但与 NestJS 一致在删除后失效登录态）
        $affectedUserIds = self::findUserIdsByRoleIds($ids);
        $q = Db::table('sys_role')->whereIn('role_id', $ids);
        TenantClause::apply($q);
        $q->update([
            'del_flag' => '2',
            'update_by' => $userName,
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
        SessionCache::clearUserSessionCacheBatch($affectedUserIds);
    }

    // ========== 数据权限 ==========

    // 更新数据权限：写 data_scope + 重写 sys_role_dept
    public static function updateDataScope(array $dto): array
    {
        $roleId = (int) ($dto['roleId'] ?? 0);
        $exist = self::findById($roleId);
        if (!$exist) {
            throw new ApiException('角色不存在或不属于当前租户');
        }
        self::assertNotSuperAdminRole($exist);
        $deptIds = self::intArr($dto['deptIds'] ?? []);
        // 校验传入部门都存在（单租户即存在性校验，含外租户部门则拒绝）
        if ($deptIds) {
            $owned = self::deptListByIdArr($deptIds);
            if (count($owned) !== count($deptIds)) {
                throw new ApiException('存在不属于当前租户的部门，操作被拒绝');
            }
        }
        $deptCheckStrictly = self::truthy($dto['deptCheckStrictly'] ?? false);
        // 父子联动时只保留叶子部门（排除选中集合内的祖先）
        $deptArr = $deptCheckStrictly ? self::deptListByIdArrFilter($deptIds) : $deptIds;

        $now = gmdate('Y-m-d H:i:s');
        // role 行写 + sys_role_dept 重写包进事务
        Db::transaction(function () use ($roleId, $dto, $deptArr, $now) {
            $upd = Db::table('sys_role')->where('role_id', $roleId);
            TenantClause::apply($upd);
            $upd->update([
                'data_scope' => (string) ($dto['dataScope'] ?? '1'),
                'dept_check_strictly' => self::boolInt($dto['deptCheckStrictly'] ?? true),
                'update_by' => (string) ($dto['updateBy'] ?? ''),
                'update_time' => $now,
            ]);
            Db::table('sys_role_dept')->where('role_id', $roleId)->delete();
            self::batchInsertJunction('sys_role_dept', 'role_id', 'dept_id', $roleId, $deptArr);
        });

        // 数据权限变更后失效该角色下用户登录态（对齐 NestJS）
        SessionCache::clearUserSessionCacheBatch(self::findUserIdsByRoleIds([$roleId]));

        // 对齐 NestJS：返回保存后的角色对象
        return self::mapDetail(self::findById($roleId));
    }

    // ========== 状态 ==========

    // 更改角色状态；失效该角色下用户登录态（对齐 NestJS）
    public static function changeStatus(int $roleId, string $status, string $userName): void
    {
        $exist = self::findById($roleId);
        if (!$exist) {
            throw new ApiException('角色不存在或不属于当前租户');
        }
        self::assertNotSuperAdminRole($exist);
        $q = Db::table('sys_role')->where('role_id', $roleId);
        TenantClause::apply($q);
        $q->update([
            'status' => $status,
            'update_by' => $userName,
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
        SessionCache::clearUserSessionCacheBatch(self::findUserIdsByRoleIds([$roleId]));
    }

    // ========== 角色下用户分配 ==========

    // 分页查询角色下用户（reverse=false 已分配 / true 未分配），返回 [rows, total]
    public static function allocatedList(int $roleId, array $filters, int $offset, int $limit, bool $reverse = false): array
    {
        // 自连接确保 createBy 对应的用户存在（对齐 NestJS innerJoin user2）；不 SELECT password
        $build = function () use ($roleId, $filters, $reverse) {
            $q = Db::table('sys_user as user')
                ->join('sys_user as user2', 'user.create_by', '=', 'user2.user_name')
                ->where('user.del_flag', '0');
            TenantClause::apply($q, 'user');
            if (!empty($filters['userName'])) {
                $q->where('user.user_name', 'like', '%' . $filters['userName'] . '%');
            }
            if (!empty($filters['phonenumber'])) {
                $q->where('user.phonenumber', 'like', '%' . $filters['phonenumber'] . '%');
            }
            if (!empty($filters['status'])) {
                $q->where('user.status', $filters['status']);
            }
            // 业务时区日期范围 → UTC（右闭区间），对齐 NestJS bizDateRangeWhere
            [$lo, $hi] = Env::bizDateRange($filters['beginTime'] ?? null, $filters['endTime'] ?? null);
            if ($lo) {
                $q->where('user.create_time', '>=', $lo);
            }
            if ($hi) {
                $q->where('user.create_time', '<=', $hi);
            }
            if (!$reverse) {
                // 已分配：内连 sys_user_role + role 限定 roleId 且未删除
                $q->join('sys_user_role as ur', 'ur.user_id', '=', 'user.user_id')
                    ->join('sys_role as r', 'r.role_id', '=', 'ur.role_id')
                    ->where('r.role_id', $roleId)
                    ->where('r.del_flag', '0');
            } else {
                // 未分配：NOT IN 子查询
                $q->whereNotIn('user.user_id', function ($sub) use ($roleId) {
                    $sub->select('u.user_id')
                        ->from('sys_user as u')
                        ->leftJoin('sys_user_role as ur', 'ur.user_id', '=', 'u.user_id')
                        ->leftJoin('sys_role as r', 'r.role_id', '=', 'ur.role_id')
                        ->where('r.role_id', $roleId);
                });
            }
            return $q;
        };

        $total = $build()->distinct()->count('user.user_id');
        $rows = $build()
            ->orderBy('user.create_time', 'asc')
            ->offset($offset)->limit($limit)
            ->get(self::userListColumns());

        return [array_map([self::class, 'mapUserRow'], $rows->all()), $total];
    }

    // 取消角色下用户授权：DELETE sys_user_role
    public static function cancel(int $roleId, array $userIds): void
    {
        self::assertRoleAndUsersSameTenant($roleId, $userIds);
        self::assertNotSuperAdminRoleId($roleId);
        $ids = self::intArr($userIds);
        if (!$ids) {
            return;
        }
        Db::table('sys_user_role')
            ->where('role_id', $roleId)
            ->whereIn('user_id', $ids)
            ->delete();
        // 取消授权后失效相关用户登录态（对齐 NestJS）
        SessionCache::clearUserSessionCacheBatch($ids);
    }

    // 给角色分配用户：INSERT IGNORE sys_user_role（去重，对齐批量去重规范）
    public static function selectAll(int $roleId, array $userIds): void
    {
        self::assertRoleAndUsersSameTenant($roleId, $userIds);
        self::assertNotSuperAdminRoleId($roleId);
        $ids = self::intArr($userIds);
        if (!$ids) {
            return;
        }
        $rows = array_map(fn ($uid) => ['user_id' => $uid, 'role_id' => $roleId], $ids);
        foreach (array_chunk($rows, 1000) as $chunk) {
            Db::table('sys_user_role')->insertOrIgnore($chunk);
        }
        // 分配角色后失效相关用户登录态，使新权限立即生效（对齐 NestJS）
        SessionCache::clearUserSessionCacheBatch($ids);
    }

    // ========== 工具 ==========

    // 从 Redis 取当前用户名（对齐 NestJS UserInfoPipe 读 admin:userName:token:{uid}）
    public static function resolveUserName(int $userId): string
    {
        return (string) (Redis::get(RedisKeys::adminName($userId)) ?? '');
    }

    // 状态字典标签（导出用）：'0'->正常 '1'->停用，缺失回原值
    public static function statusLabel(string $status): string
    {
        return ['0' => '正常', '1' => '停用'][$status] ?? $status;
    }

    // 查这些角色下的所有用户 id（角色/数据权限变更后失效其登录态用），对齐 NestJS findUserIdsByRoleIds
    private static function findUserIdsByRoleIds(array $roleIds): array
    {
        $ids = self::intArr($roleIds);
        if (!$ids) {
            return [];
        }
        $rows = Db::table('sys_user_role')->whereIn('role_id', $ids)->distinct()->pluck('user_id')->all();
        return array_map('intval', $rows);
    }

    // 非系统租户建/改角色时，所选菜单必须是本租户套餐菜单子集，防越套餐提权（对齐 NestJS assertMenusInTenantPackage）
    private static function assertMenusInTenantPackage(array $menuIds): void
    {
        if (TenantContext::isIgnore() || !TenantContext::isEnabled()) {
            return;
        }
        $tenantId = TenantContext::getTenantId();
        if ($tenantId === null || $tenantId === 0) {
            return;
        }
        $allowed = TenantService::getTenantAllowedMenuIds($tenantId);
        if ($allowed === null) {
            return;
        }
        $allowedSet = array_flip(array_map('intval', $allowed));
        foreach ($menuIds as $id) {
            if (!isset($allowedSet[(int) $id])) {
                throw new ApiException('所选菜单超出当前租户套餐范围');
            }
        }
    }

    // 同租户校验：角色 + 全部用户必须属于当前租户，防跨租户授权（对齐 NestJS assertSameTenant）
    // TENANT_ENABLE=false 或忽略上下文时为 no-op（filter() 返回 null）
    private static function assertRoleAndUsersSameTenant(int $roleId, array $userIds): void
    {
        if (TenantClause::filter() === null) {
            return;
        }
        $tenantId = TenantContext::getTenantId();
        $role = Db::table('sys_role')->where('role_id', $roleId)->where('tenant_id', $tenantId)->first();
        if (!$role) {
            throw new ApiException('角色不存在或不属于当前租户');
        }
        $ids = self::intArr($userIds);
        if ($ids) {
            $cnt = Db::table('sys_user')->whereIn('user_id', $ids)->where('tenant_id', $tenantId)->count();
            if ($cnt !== count($ids)) {
                throw new ApiException('存在不属于当前租户的用户，操作被拒绝');
            }
        }
    }

    // 部门存在性查询（对齐 NestJS deptService.listByIdArr）
    private static function deptListByIdArr(array $deptIds): array
    {
        $ids = self::intArr($deptIds);
        if (!$ids) {
            return [];
        }
        $q = Db::table('sys_dept')->whereIn('dept_id', $ids)->where('del_flag', '0');
        TenantClause::apply($q);
        return $q->pluck('dept_id')->all();
    }

    // 只取叶子部门（排除选中集合内作为他人祖先的部门），对齐 NestJS listByIdArrFilter
    private static function deptListByIdArrFilter(array $deptIds): array
    {
        $ids = self::intArr($deptIds);
        if (!$ids) {
            return [];
        }
        $q = Db::table('sys_dept as dept')
            ->where('dept.del_flag', '0')
            ->whereIn('dept.dept_id', $ids);
        TenantClause::apply($q, 'dept');
        $rows = $q
            ->whereRaw(
                'NOT EXISTS (SELECT dept2.dept_id FROM sys_dept dept2 WHERE dept2.del_flag = 0'
                . ' AND dept.dept_id != dept2.dept_id'
                . ' AND dept2.dept_id IN (' . implode(',', $ids) . ')'
                . " AND concat('.', dept2.mpath) like concat('%.', dept.dept_id, '.%'))"
            )
            ->pluck('dept.dept_id')
            ->all();
        return array_map('intval', $rows);
    }

    // 批量插联表（id 列表去重分片）
    private static function batchInsertJunction(string $table, string $leftCol, string $rightCol, int $leftId, array $rightIds): void
    {
        if (!$rightIds) {
            return;
        }
        $rows = array_map(fn ($rid) => [$leftCol => $leftId, $rightCol => $rid], $rightIds);
        foreach (array_chunk($rows, 1000) as $chunk) {
            Db::table($table)->insertOrIgnore($chunk);
        }
    }

    // user 列表列（排除 password/salt 等 select:false 列）
    private static function userListColumns(): array
    {
        return [
            'user.user_id', 'user.user_name', 'user.nick_name', 'user.user_type', 'user.email',
            'user.phonenumber', 'user.sex', 'user.avatar', 'user.status', 'user.login_ip', 'user.login_date',
            'user.create_time', 'user.create_by', 'user.remark', 'user.dept_dept_id',
        ];
    }

    // user 行 -> VO（含 dept 子对象，不含 password）
    private static function mapUserRow(object $r): array
    {
        $dept = null;
        if ($r->dept_dept_id !== null) {
            $dq = Db::table('sys_dept')->where('dept_id', $r->dept_dept_id);
            TenantClause::apply($dq);
            $d = $dq->first();
            if ($d) {
                $dept = ['deptId' => (int) $d->dept_id, 'deptName' => $d->dept_name];
            }
        }
        return [
            'userId' => (int) $r->user_id,
            'userName' => $r->user_name,
            'nickName' => $r->nick_name,
            'userType' => $r->user_type,
            'email' => $r->email,
            'phonenumber' => $r->phonenumber,
            'sex' => $r->sex,
            'avatar' => $r->avatar,
            'status' => $r->status,
            'loginIp' => $r->login_ip,
            'loginDate' => $r->login_date,
            'createTime' => $r->create_time,
            'createBy' => $r->create_by,
            'remark' => $r->remark,
            'deptId' => $r->dept_dept_id === null ? null : (int) $r->dept_dept_id,
            'dept' => $dept,
        ];
    }

    // list 行 -> VO（仅 select 白名单字段）
    private static function mapListRow(object $r): array
    {
        return [
            'roleId' => (int) $r->role_id,
            'roleName' => $r->role_name,
            'roleKey' => $r->role_key,
            'createTime' => $r->create_time,
            'status' => $r->status,
            'roleSort' => (int) $r->role_sort,
            'createBy' => $r->create_by,
            'remark' => $r->remark,
        ];
    }

    // 单条详情 VO（隐藏 delFlag/tenantId/updateTime/updateBy）
    private static function mapDetail(object $r): array
    {
        return [
            'roleId' => (int) $r->role_id,
            'roleName' => $r->role_name,
            'roleKey' => $r->role_key,
            'roleSort' => (int) $r->role_sort,
            'dataScope' => $r->data_scope,
            'menuCheckStrictly' => (bool) $r->menu_check_strictly,
            'deptCheckStrictly' => (bool) $r->dept_check_strictly,
            'status' => $r->status,
            'createTime' => $r->create_time,
            'createBy' => $r->create_by,
            'remark' => $r->remark,
        ];
    }

    // 入参 id 数组归一为正整数（过滤空/0）
    private static function intArr($arr): array
    {
        if (!is_array($arr)) {
            return [];
        }
        $out = [];
        foreach ($arr as $v) {
            $n = (int) $v;
            if ($n > 0) {
                $out[] = $n;
            }
        }
        return array_values(array_unique($out));
    }

    // 布尔转 tinyint（菜单/部门联动列）
    private static function boolInt($v): int
    {
        return self::truthy($v) ? 1 : 0;
    }

    // 宽松真值判断（兼容前端传 true/'true'/1/'1'）
    private static function truthy($v): bool
    {
        return $v === true || $v === 1 || $v === '1' || $v === 'true';
    }
}
