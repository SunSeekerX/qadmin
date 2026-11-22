<?php

namespace app\modules\system\user;

use support\Db;
use support\Redis;
use app\common\ApiException;
use app\common\Crypto;
use app\common\RedisKeys;
use app\common\Env;
use app\common\SessionCache;
use app\modules\system\i18n\BizErrors;
use app\modules\system\tenant\TenantClause;
use app\modules\system\tenant\TenantContext;

// 用户服务：完整 CRUD + 鉴权所需查询。表名为无前缀 user，关联表 TypeORM 风格
// 隔离表：管理后台读写经 TenantClause 加 tenant_id 过滤/落库（TENANT_ENABLE=false 时全部 no-op，seed 库无该列）
// 注意：登录态查询（findOneByUsername）在鉴权前调用，此时无活动租户上下文，TenantClause 自然 no-op，不影响登录
class UserService
{
    // 超级管理员账号固定 user_id=1，受保护：禁止停用/改角色/重置密码/删除（对齐 NestJS SUPER_ADMIN_USER_ID）
    private const SUPER_ADMIN_USER_ID = 1;

    // 超级管理员账号(user_id=1)受保护，禁止停用/改角色/重置密码/删除（对齐 NestJS assertNotSuperAdminUser）
    private static function assertNotSuperAdminUser(int $userId): void
    {
        if ($userId === self::SUPER_ADMIN_USER_ID) {
            throw new ApiException('超级管理员账号受保护，不允许该操作');
        }
    }

    // 禁止经管理接口把超级管理员角色(role_key='admin')授予账号，防绕过角色锚点保护（对齐 NestJS assertNoSuperAdminRole）
    private static function assertNoSuperAdminRole(array $roleIdArr): void
    {
        if (!$roleIdArr) {
            return;
        }
        $admin = Db::table('sys_role')->whereIn('role_id', $roleIdArr)->where('role_key', 'admin')->first();
        if ($admin) {
            throw new ApiException('超级管理员角色不允许通过该接口分配');
        }
    }

    // ========== 登录/鉴权查询（沿用原有口径）==========

    // 登录用：按用户名取用户，排除停用/删除，含 password/salt
    public static function findOneByUsername(string $username): ?object
    {
        $q = Db::table('sys_user')
            ->where('user_name', $username)
            ->where('del_flag', '0')
            ->where('status', '0');
        TenantClause::apply($q);
        $user = $q->first();
        if (!$user) {
            return null;
        }
        if ($user->dept_dept_id !== null) {
            $user->dept_id = $user->dept_dept_id;
        }
        return $user;
    }

    public static function findById(int $userId): ?object
    {
        $q = Db::table('sys_user')->where('user_id', $userId);
        TenantClause::apply($q);
        return $q->first();
    }

    // getInfo/getRouters 用：取用户全量信息（角色/部门/岗位），关联在代码里拼
    public static function findOneUserAllById(int $userId): ?array
    {
        $uq = Db::table('sys_user')
            ->where('user_id', $userId)
            ->where('del_flag', '0')
            ->where('status', '0');
        TenantClause::apply($uq);
        $user = $uq->first();
        if (!$user) {
            return null;
        }

        $rq = Db::table('sys_role as role')
            ->join('sys_user_role', 'role.role_id', '=', 'sys_user_role.role_id')
            ->where('sys_user_role.user_id', $userId)
            ->where('role.del_flag', '0')
            ->where('role.status', '0');
        TenantClause::apply($rq, 'role');
        $roleRows = $rq->get(['role.role_id', 'role.role_key', 'role.role_name']);
        $roles = array_map(fn ($r) => ['roleId' => $r->role_id, 'roleKey' => $r->role_key, 'roleName' => $r->role_name], $roleRows->all());

        $dept = null;
        if ($user->dept_dept_id !== null) {
            $dq = Db::table('sys_dept')->where('dept_id', $user->dept_dept_id)->where('del_flag', '0')->where('status', '0');
            TenantClause::apply($dq);
            $d = $dq->first();
            if ($d) {
                $dept = ['deptId' => $d->dept_id, 'deptName' => $d->dept_name];
            }
        }

        $pq = Db::table('sys_post as post')
            ->join('sys_user_post', 'post.post_id', '=', 'sys_user_post.post_id')
            ->where('sys_user_post.user_id', $userId);
        TenantClause::apply($pq, 'post');
        $postRows = $pq->get(['post.post_id', 'post.post_name']);
        $posts = array_map(fn ($p) => ['postId' => $p->post_id, 'postName' => $p->post_name], $postRows->all());

        return [
            'userId' => $user->user_id,
            'userName' => $user->user_name,
            'nickName' => $user->nick_name,
            'userType' => $user->user_type ?? null,
            'email' => $user->email ?? null,
            'phonenumber' => $user->phonenumber ?? null,
            'sex' => $user->sex ?? null,
            'avatar' => $user->avatar ?? null,
            'status' => $user->status,
            'loginIp' => $user->login_ip ?? null,
            'remark' => $user->remark ?? null,
            'tenantId' => $user->tenant_id ?? 0,
            'deptId' => $user->dept_dept_id,
            'dept' => $dept,
            'roles' => $roles,
            'posts' => $posts,
        ];
    }

    // ========== 列表 / 导出 ==========

    // 分页查询用户列表。reqDto: 已校验的查询条件数组；dataScopeSql: 数据权限 SQL 片段或 null
    // 数据范围作用于目标用户，与详情和导出使用相同的 user/dept 别名。
    public static function list(array $dto, ?string $dataScopeSql): array
    {
        $deptId = $dto['deptId'] ?? '';
        $qb = Db::table('sys_user as user');
        if ($deptId !== '' && $deptId !== null) {
            $qb->join('sys_dept as dept', function ($join) use ($deptId) {
                $join->on('user.dept_dept_id', '=', 'dept.dept_id')
                    ->whereRaw("concat('.',dept.mpath) like ?", ['%.' . (int) $deptId . '.%']);
            });
        } else {
            $qb->leftJoin('sys_dept as dept', 'user.dept_dept_id', '=', 'dept.dept_id');
        }
        if ($dataScopeSql !== null && $dataScopeSql !== '') {
            $qb->whereRaw($dataScopeSql);
        }
        $qb->where('user.del_flag', '0');
        TenantClause::apply($qb, 'user');
        if (!empty($dto['userName'])) {
            $qb->where('user.user_name', 'like', '%' . $dto['userName'] . '%');
        }
        if (!empty($dto['phonenumber'])) {
            $qb->where('user.phonenumber', 'like', '%' . $dto['phonenumber'] . '%');
        }
        if (!empty($dto['status'])) {
            $qb->where('user.status', $dto['status']);
        }
        if (!empty($dto['params']) && (!empty($dto['params']['beginTime']) || !empty($dto['params']['endTime']))) {
            [$lo, $hi] = Env::bizDateRange($dto['params']['beginTime'] ?? null, $dto['params']['endTime'] ?? null);
            if ($lo) {
                $qb->where('user.create_time', '>=', $lo);
            }
            if ($hi) {
                $qb->where('user.create_time', '<=', $hi);
            }
        }

        // count（去掉 dept.* select，仅计数）
        $total = (clone $qb)->count('user.user_id');

        $qb->orderBy('user.create_time', 'asc');
        // 对齐 PaginationPipe：pageSize 缺省 take=0（LIMIT 0 不返回行）
        $take = (int) ($dto['pageSize'] ?? 0);
        $skip = isset($dto['pageNum']) ? ((int) $dto['pageNum'] - 1) * $take : 0;
        $qb->offset(max(0, $skip))->limit($take);

        $rows = $qb->get([
            'user.create_time', 'user.update_time', 'user.create_by', 'user.update_by', 'user.remark',
            'user.user_id', 'user.user_name', 'user.nick_name', 'user.user_type', 'user.email', 'user.phonenumber',
            'user.sex', 'user.avatar', 'user.status', 'user.del_flag', 'user.login_ip', 'user.login_date',
            'user.allow_multi_session', 'user.dept_dept_id',
            'dept.dept_id as d_dept_id', 'dept.parent_dept_id as d_parent_dept_id', 'dept.dept_name as d_dept_name',
            'dept.order_num as d_order_num', 'dept.leader as d_leader', 'dept.phone as d_phone', 'dept.email as d_email',
            'dept.status as d_status', 'dept.del_flag as d_del_flag', 'dept.mpath as d_mpath',
        ])->all();

        $list = array_map(fn ($r) => self::serializeUserRow($r), $rows);
        return ['rows' => $list, 'total' => $total];
    }

    // 把 user + dept join 行序列化为 NestJS 实体形态（camelCase，password/salt 不出现）
    private static function serializeUserRow(object $r): array
    {
        $dept = null;
        if ($r->d_dept_id !== null) {
            $dept = [
                'deptId' => $r->d_dept_id,
                'parentId' => $r->d_parent_dept_id,
                'deptName' => $r->d_dept_name,
                'orderNum' => $r->d_order_num,
                'leader' => $r->d_leader,
                'phone' => $r->d_phone,
                'email' => $r->d_email,
                'status' => $r->d_status,
                'delFlag' => $r->d_del_flag,
                'mpath' => $r->d_mpath,
            ];
        }
        return [
            'createTime' => $r->create_time,
            'updateTime' => $r->update_time,
            'createBy' => $r->create_by,
            'updateBy' => $r->update_by,
            'remark' => $r->remark,
            'userId' => $r->user_id,
            'userName' => $r->user_name,
            'nickName' => $r->nick_name,
            'userType' => $r->user_type,
            'email' => $r->email,
            'phonenumber' => $r->phonenumber,
            'sex' => $r->sex,
            'avatar' => $r->avatar,
            'status' => $r->status,
            'delFlag' => $r->del_flag,
            'loginIp' => $r->login_ip,
            'loginDate' => $r->login_date,
            'allowMultiSession' => $r->allow_multi_session,
            'dept' => $dept,
        ];
    }

    // ========== 选项 / 详情 ==========

    // 全部岗位（下拉用），对齐 PostService.list 无筛选口径
    public static function listAllPosts(): array
    {
        $q = Db::table('sys_post');
        TenantClause::apply($q);
        $rows = $q
            ->orderBy('post_sort', 'asc')
            ->orderBy('create_time', 'asc')
            ->get(['post_id', 'post_code', 'post_name', 'create_time', 'post_sort', 'status', 'create_by', 'remark'])
            ->all();
        return array_map(fn ($p) => [
            'postId' => $p->post_id, 'postCode' => $p->post_code, 'postName' => $p->post_name,
            'createTime' => $p->create_time, 'postSort' => $p->post_sort, 'status' => $p->status,
            'createBy' => $p->create_by, 'remark' => $p->remark,
        ], $rows);
    }

    // 全部角色（下拉用），del_flag=0，按 role_sort/create_time 升序
    public static function listAllRoles(): array
    {
        $q = Db::table('sys_role')->where('del_flag', '0');
        TenantClause::apply($q);
        $rows = $q
            ->orderBy('role_sort', 'asc')
            ->orderBy('create_time', 'asc')
            ->get(['role_id', 'role_name', 'role_key', 'create_time', 'status', 'role_sort', 'create_by', 'remark'])
            ->all();
        return array_map(fn ($r) => [
            'roleId' => $r->role_id, 'roleName' => $r->role_name, 'roleKey' => $r->role_key,
            'createTime' => $r->create_time, 'status' => $r->status, 'roleSort' => $r->role_sort,
            'createBy' => $r->create_by, 'remark' => $r->remark,
        ], $rows);
    }

    // 通过 id 查用户全量信息（dept del_flag=0 / posts 全量 / roles del_flag=0），用于 profile/one/authRole
    public static function userAllInfo(int $userId, ?string $dataScopeSql = null): ?array
    {
        $uq = Db::table('sys_user as user')->where('user.user_id', $userId)->where('user.del_flag', '0');
        TenantClause::apply($uq, 'user');
        if ($dataScopeSql !== null && $dataScopeSql !== '') {
            $uq->leftJoin('sys_dept as dept', 'user.dept_dept_id', '=', 'dept.dept_id')->whereRaw($dataScopeSql);
        }
        $user = $uq->first(['user.*']);
        if (!$user) {
            throw BizErrors::bizError('NOT_FOUND');
        }

        $dept = null;
        if ($user->dept_dept_id !== null) {
            $dq = Db::table('sys_dept')->where('dept_id', $user->dept_dept_id)->where('del_flag', '0');
            TenantClause::apply($dq);
            $d = $dq->first();
            if ($d) {
                $dept = [
                    'deptId' => $d->dept_id, 'parentId' => $d->parent_dept_id, 'deptName' => $d->dept_name,
                    'orderNum' => $d->order_num, 'leader' => $d->leader, 'phone' => $d->phone, 'email' => $d->email,
                    'status' => $d->status, 'delFlag' => $d->del_flag, 'mpath' => $d->mpath,
                ];
            }
        }

        $pq = Db::table('sys_post as post')
            ->join('sys_user_post', 'post.post_id', '=', 'sys_user_post.post_id')
            ->where('sys_user_post.user_id', $userId);
        TenantClause::apply($pq, 'post');
        $postRows = $pq
            ->get(['post.post_id', 'post.post_code', 'post.post_name', 'post.post_sort', 'post.status'])
            ->all();
        $posts = array_map(fn ($p) => [
            'postId' => $p->post_id, 'postCode' => $p->post_code, 'postName' => $p->post_name,
            'postSort' => $p->post_sort, 'status' => $p->status,
        ], $postRows);

        $rq = Db::table('sys_role as role')
            ->join('sys_user_role', 'role.role_id', '=', 'sys_user_role.role_id')
            ->where('sys_user_role.user_id', $userId)
            ->where('role.del_flag', '0');
        TenantClause::apply($rq, 'role');
        $roleRows = $rq
            ->get(['role.role_id', 'role.role_name', 'role.role_key', 'role.role_sort', 'role.data_scope', 'role.status', 'role.create_time', 'role.create_by', 'role.remark'])
            ->all();
        $roles = array_map(fn ($r) => [
            'roleId' => $r->role_id, 'roleName' => $r->role_name, 'roleKey' => $r->role_key, 'roleSort' => $r->role_sort,
            'dataScope' => $r->data_scope, 'status' => $r->status, 'createTime' => $r->create_time,
            'createBy' => $r->create_by, 'remark' => $r->remark,
        ], $roleRows);

        return [
            'createTime' => $user->create_time,
            'updateTime' => $user->update_time,
            'createBy' => $user->create_by,
            'updateBy' => $user->update_by,
            'remark' => $user->remark,
            'userId' => $user->user_id,
            'userName' => $user->user_name,
            'nickName' => $user->nick_name,
            'userType' => $user->user_type,
            'email' => $user->email,
            'phonenumber' => $user->phonenumber,
            'sex' => $user->sex,
            'avatar' => $user->avatar,
            'status' => $user->status,
            'delFlag' => $user->del_flag,
            'loginIp' => $user->login_ip,
            'loginDate' => $user->login_date,
            'allowMultiSession' => $user->allow_multi_session,
            'dept' => $dept,
            'posts' => $posts,
            'roles' => $roles,
        ];
    }

    // 查询用户被分配的角色 + 全部角色列表（每项带 flag 是否拥有）
    public static function authRole(int $userId): array
    {
        $rows = self::listAllRoles();
        $user = self::userAllInfo($userId);
        $ownRoleIds = $user ? array_column($user['roles'], 'roleId') : [];
        $roles = array_map(function ($item) use ($ownRoleIds) {
            $item['flag'] = in_array($item['roleId'], $ownRoleIds, true);
            return $item;
        }, $rows);
        return ['roles' => $roles, 'user' => $user];
    }

    // 通过用户名取用户（排除删除，任意状态），用于新增/编辑重名校验
    public static function findOneByUserNameState(string $username): ?object
    {
        $q = Db::table('sys_user')
            ->where('user_name', $username)
            ->where('del_flag', '0');
        TenantClause::apply($q);
        return $q->first(['user_id', 'user_name', 'password', 'salt', 'status', 'del_flag']);
    }

    // ========== 关联解析（数量必须与入参一致，否则拒绝）==========

    private static function resolveDeptId(?int $deptId): ?int
    {
        if (!$deptId) {
            return null;
        }
        $q = Db::table('sys_dept')->where('dept_id', $deptId);
        TenantClause::apply($q);
        $dept = $q->first();
        if (!$dept) {
            throw new ApiException('部门不存在或不属于当前租户');
        }
        return (int) $dept->dept_id;
    }

    private static function resolvePostIds(array $postIds): array
    {
        if (!$postIds) {
            return [];
        }
        $q = Db::table('sys_post')->whereIn('post_id', $postIds);
        TenantClause::apply($q);
        $found = $q->pluck('post_id')->all();
        if (count($found) !== count($postIds)) {
            throw new ApiException('存在不属于当前租户的岗位，操作被拒绝');
        }
        return array_map('intval', $found);
    }

    private static function resolveRoleIds(array $roleIds): array
    {
        if (!$roleIds) {
            return [];
        }
        $q = Db::table('sys_role')->where('del_flag', '0')->whereIn('role_id', $roleIds);
        TenantClause::apply($q);
        $found = $q->pluck('role_id')->all();
        if (count($found) !== count($roleIds)) {
            throw new ApiException('存在不属于当前租户的角色，操作被拒绝');
        }
        return array_map('intval', $found);
    }

    // ========== 写操作 ==========

    // 校验当前租户账号数未超套餐上限（account_count=0 不限；系统租户/多租户关闭不限），对齐 NestJS validAccountCount
    private static function validAccountCount(int $addCount): void
    {
        if (!TenantContext::isEnabled()) {
            return;
        }
        $tenantId = TenantContext::getRequiredTenantId();
        if ($tenantId === 0) {
            return;
        }
        $tenant = Db::table('sys_tenant')->where('tenant_id', $tenantId)->where('del_flag', '0')->first();
        if (!$tenant || (int) $tenant->account_count <= 0) {
            return;
        }
        $current = Db::table('sys_user')->where('tenant_id', $tenantId)->where('del_flag', '0')->count();
        if ($current + $addCount > (int) $tenant->account_count) {
            throw new ApiException('当前租户账号数已达上限（' . (int) $tenant->account_count . '），无法新增');
        }
    }

    // 新增用户：INSERT user 行 + 写 sys_user_role / sys_user_post 关联
    public static function addUser(array $dto): void
    {
        self::assertNoSuperAdminRole(array_map('intval', $dto['roleIds'] ?? []));
        $deptId = self::resolveDeptId(isset($dto['deptId']) ? (int) $dto['deptId'] : null);
        $postIds = self::resolvePostIds(array_map('intval', $dto['postIds'] ?? []));
        $roleIds = self::resolveRoleIds(array_map('intval', $dto['roleIds'] ?? []));
        self::validAccountCount(1);

        $salt = '';
        $password = '';
        if (!empty($dto['password'])) {
            $password = Crypto::hashBcrypt($dto['password']);
        }
        $now = gmdate('Y-m-d H:i:s');
        $userId = Db::table('sys_user')->insertGetId(TenantClause::stamp([
            'user_name' => $dto['userName'],
            'nick_name' => $dto['nickName'],
            'user_type' => $dto['userType'] ?? '00',
            'email' => $dto['email'] ?? null,
            'phonenumber' => $dto['phonenumber'] ?? null,
            'sex' => $dto['sex'] ?? '0',
            'avatar' => $dto['avatar'] ?? '',
            'password' => $password,
            'salt' => $salt,
            'status' => $dto['status'] ?? '0',
            'del_flag' => '0',
            'login_ip' => $dto['loginIp'] ?? '',
            'login_date' => $dto['loginDate'] ?? null,
            'dept_dept_id' => $deptId,
            'allow_multi_session' => (int) ($dto['allowMultiSession'] ?? 0),
            'remark' => $dto['remark'] ?? '',
            'create_by' => $dto['createBy'] ?? '',
            'update_by' => $dto['updateBy'] ?? '',
            'create_time' => $now,
            'update_time' => $now,
        ]));
        self::replaceRoleRows((int) $userId, $roleIds);
        self::replacePostRows((int) $userId, $postIds);
    }

    // 编辑用户：更新 user 列（不含 password）+ 替换关联行；版本号 bump 强制重登
    public static function updateUser(array $dto): void
    {
        $userId = (int) $dto['userId'];
        // 超管账号(user_id=1)不经用户管理编辑（防剥离其 admin 角色锚点，对齐 NestJS）
        self::assertNotSuperAdminUser($userId);
        $exist = self::findById($userId);
        if (!$exist) {
            throw new ApiException('用户不存在或不属于当前租户');
        }
        self::assertNoSuperAdminRole(array_map('intval', $dto['roleIds'] ?? []));
        $deptId = self::resolveDeptId(isset($dto['deptId']) ? (int) $dto['deptId'] : null);
        $postIds = self::resolvePostIds(array_map('intval', $dto['postIds'] ?? []));
        $roleIds = self::resolveRoleIds(array_map('intval', $dto['roleIds'] ?? []));

        $set = ['update_time' => gmdate('Y-m-d H:i:s')];
        foreach ([
            'userName' => 'user_name', 'nickName' => 'nick_name', 'userType' => 'user_type', 'email' => 'email',
            'phonenumber' => 'phonenumber', 'sex' => 'sex', 'avatar' => 'avatar', 'status' => 'status',
            'remark' => 'remark', 'updateBy' => 'update_by',
        ] as $k => $col) {
            if (array_key_exists($k, $dto)) {
                $set[$col] = $dto[$k];
            }
        }
        if (array_key_exists('allowMultiSession', $dto)) {
            $set['allow_multi_session'] = (int) $dto['allowMultiSession'];
        }
        $set['dept_dept_id'] = $deptId;
        $q = Db::table('sys_user')->where('user_id', $userId);
        TenantClause::apply($q);
        $q->update($set);
        self::replaceRoleRows($userId, $roleIds);
        self::replacePostRows($userId, $postIds);
        self::bumpVersionIfExists($userId);
    }

    // 删除用户（软删，del_flag=2）。NestJS 不清 Redis 会话/版本
    public static function delete(array $userIdArr, string $userName): void
    {
        if (in_array(self::SUPER_ADMIN_USER_ID, array_map('intval', $userIdArr), true)) {
            throw new ApiException('超级管理员账号不允许删除');
        }
        $q = Db::table('sys_user')->whereIn('user_id', $userIdArr);
        TenantClause::apply($q);
        $q->update([
            'update_by' => $userName,
            'del_flag' => '2',
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
    }

    // 重置密码（bcrypt），版本号 bump 强制重登
    public static function resetPwd(int $userId, string $password, string $updateBy): void
    {
        self::assertNotSuperAdminUser($userId);
        $user = self::findById($userId);
        if (!$user) {
            throw new ApiException('用户不存在或不属于当前租户');
        }
        $q = Db::table('sys_user')->where('user_id', $userId);
        TenantClause::apply($q);
        $q->update([
            'update_by' => $updateBy,
            'salt' => '',
            'password' => Crypto::hashBcrypt($password),
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
        self::bumpVersionIfExists($userId);
    }

    // 给用户分配角色（替换 sys_user_role）。NestJS 不 bump 版本
    public static function updateAuthRole(int $userId, array $roleIdArr, string $updateBy): void
    {
        self::assertNotSuperAdminUser($userId);
        self::assertNoSuperAdminRole(array_map('intval', $roleIdArr));
        $user = self::findById($userId);
        if (!$user) {
            throw new ApiException('用户不存在或不属于当前租户');
        }
        $roleIds = self::resolveRoleIds(array_map('intval', $roleIdArr));
        $q = Db::table('sys_user')->where('user_id', $userId);
        TenantClause::apply($q);
        $q->update([
            'update_by' => $updateBy,
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
        self::replaceRoleRows($userId, $roleIds);
    }

    // 改变用户状态。NestJS 不 bump 版本/清会话
    public static function changeStatus(int $userId, string $status, string $updateBy): void
    {
        self::assertNotSuperAdminUser($userId);
        $q = Db::table('sys_user')->where('user_id', $userId);
        TenantClause::apply($q);
        $q->update([
            'status' => $status,
            'update_by' => $updateBy,
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
    }

    // 更新自己的信息（白名单 nick_name/email/phonenumber/sex/avatar）
    public static function updataProfile(array $fields, int $userId): void
    {
        $allow = ['nickName' => 'nick_name', 'email' => 'email', 'phonenumber' => 'phonenumber', 'sex' => 'sex', 'avatar' => 'avatar'];
        $set = [];
        foreach ($allow as $k => $col) {
            if (array_key_exists($k, $fields) && $fields[$k] !== null) {
                $set[$col] = $fields[$k];
            }
        }
        if (!$set) {
            return;
        }
        $set['update_time'] = gmdate('Y-m-d H:i:s');
        $q = Db::table('sys_user')->where('user_id', $userId);
        $q->update($set);
    }

    // 更新自己的密码（bcrypt 校验旧密码）
    public static function updateSelfPwd(string $oldPassword, string $newPassword, int $userId): void
    {
        $user = Db::table('sys_user')->where('user_id', $userId)->where('del_flag', '0')->first();
        if (!$user || !Crypto::checkBcrypt($oldPassword, $user->password)) {
            throw new ApiException('旧密码错误');
        }
        $q = Db::table('sys_user')->where('user_id', $user->user_id);
        $q->update([
            'password' => Crypto::hashBcrypt($newPassword),
            'salt' => '',
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
        self::bumpVersionIfExists((int) $user->user_id);
    }

    // 批量导入：逐行校验后单条多行 INSERT（仅 user 列，xlsx 模板无角色/岗位）
    public static function insert(array $data, string $userName): void
    {
        self::validAccountCount(count($data));
        $now = gmdate('Y-m-d H:i:s');
        $userArr = [];
        foreach ($data as $it) {
            if (empty($it['userName']) || empty($it['password']) || empty($it['nickName'])) {
                throw new ApiException('用户账号、用户昵称、用户密码不能为空');
            }
            if (self::findOneByUsername($it['userName'])) {
                throw new ApiException('用户账号已存在，请检查');
            }
            $deptId = self::resolveDeptId(!empty($it['deptId']) ? (int) $it['deptId'] : null);
            $userArr[] = TenantClause::stamp([
                'user_name' => $it['userName'],
                'nick_name' => $it['nickName'],
                'phonenumber' => $it['phonenumber'] ?? null,
                'password' => Crypto::hashBcrypt($it['password']),
                'salt' => '',
                'status' => $it['status'] ?? '0',
                'user_type' => '00',
                'sex' => '0',
                'avatar' => '',
                'del_flag' => '0',
                'login_ip' => '',
                'dept_dept_id' => $deptId,
                'allow_multi_session' => 0,
                'remark' => '',
                'create_by' => $userName,
                'update_by' => $userName,
                'create_time' => $now,
                'update_time' => $now,
            ]);
        }
        if (!$userArr) {
            return;
        }
        foreach (array_chunk($userArr, 1000) as $chunk) {
            Db::table('sys_user')->insert($chunk);
        }
    }

    // ========== 私有：关联行替换 / 版本号 ==========

    private static function replaceRoleRows(int $userId, array $roleIds): void
    {
        Db::table('sys_user_role')->where('user_id', $userId)->delete();
        if ($roleIds) {
            $rows = array_map(fn ($rid) => ['user_id' => $userId, 'role_id' => $rid], $roleIds);
            Db::table('sys_user_role')->insert($rows);
        }
    }

    private static function replacePostRows(int $userId, array $postIds): void
    {
        Db::table('sys_user_post')->where('user_id', $userId)->delete();
        if ($postIds) {
            $rows = array_map(fn ($pid) => ['user_id' => $userId, 'post_id' => $pid], $postIds);
            Db::table('sys_user_post')->insert($rows);
        }
    }

    // 仅当版本号 key 已存在（用户在线）时置 2，触发下次请求 pv 不匹配重登
    private static function bumpVersionIfExists(int $userId): void
    {
        SessionCache::clearUserSessionCache($userId);
    }

    // 从 Redis 取操作者 userName（对齐 NestJS UserInfoPipe 读 admin:userName:token:{uid}）
    public static function resolveOperName(int $userId): string
    {
        return Redis::get(RedisKeys::adminName($userId)) ?? '未知';
    }

    // ========== 分页偏好（sys_ui_pref）==========

    // 读取用户分页偏好映射 {位置key: pageSize}，无行/解析失败返回 {}
    public static function getPagination(int $userId): array
    {
        $row = Db::table('sys_ui_pref')->where('user_id', $userId)->first();
        if (!$row || !$row->pagination) {
            return [];
        }
        $map = json_decode($row->pagination, true);
        return is_array($map) ? $map : [];
    }

    // 保存某位置选择的 pageSize（读-改-写整张 JSON 映射）
    public static function setPagination(int $userId, string $key, int $size): void
    {
        $row = Db::table('sys_ui_pref')->where('user_id', $userId)->first();
        $now = gmdate('Y-m-d H:i:s');
        if (!$row) {
            Db::table('sys_ui_pref')->insert([
                'user_id' => $userId,
                'pagination' => json_encode([$key => $size], JSON_UNESCAPED_UNICODE),
                'create_time' => $now,
                'update_time' => $now,
            ]);
            return;
        }
        $map = json_decode($row->pagination ?: '{}', true);
        if (!is_array($map)) {
            $map = [];
        }
        $map[$key] = $size;
        Db::table('sys_ui_pref')->where('id', $row->id)->update([
            'pagination' => json_encode($map, JSON_UNESCAPED_UNICODE),
            'update_time' => $now,
        ]);
    }

    // 解析分页挡位配置（config 表 key=pagination_page_sizes_admin），Redis 缓存优先
    // 返回正整数数组或 null（格式非法/缺失由前端兜底）
    public static function getPageSizes(): ?array
    {
        $cacheKey = RedisKeys::sysConfig('pagination_page_sizes_admin');
        $value = Redis::get($cacheKey);
        if ($value === null) {
            $row = Db::table('sys_config')->where('config_key', 'pagination_page_sizes_admin')->first();
            $value = $row ? $row->config_value : null;
            if ($value !== null) {
                Redis::setex($cacheKey, RedisKeys::TTL_CONFIG_CACHE, $value);
            }
        }
        if ($value === null) {
            return null;
        }
        $parsed = json_decode($value, true);
        if (!is_array($parsed) || !$parsed) {
            return null;
        }
        foreach ($parsed as $item) {
            if (!is_int($item) || $item <= 0) {
                return null;
            }
        }
        return array_values($parsed);
    }
}
