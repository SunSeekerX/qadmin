<?php

namespace app\modules\system\tenant;

use support\Db;
use app\common\ApiException;
use app\common\Crypto;
use app\modules\system\i18n\BizErrors;
use app\modules\system\config\ConfigService;
use app\modules\login\AuthService;

// 租户服务：静态方法 + query builder，关联在代码里拼（sys_role_menu / sys_user_role），无 ORM 关系
// 逐行对齐 NestJS TenantService。租户表 sys_tenant 自身不隔离（@TenantIgnore），仅平台超管操作
class TenantService
{
    // 系统内置租户的套餐编号标识（平台超管所在租户 tenant_id=0 亦 package_id=0）
    const PACKAGE_ID_SYSTEM = 0;

    // 详情/列表全列
    private const DETAIL_COLS = ['tenant_id', 'name', 'contact_name', 'contact_mobile', 'website',
        'contact_user_id', 'status', 'package_id', 'expire_time', 'account_count', 'del_flag',
        'create_time', 'update_time', 'create_by', 'update_by', 'remark'];

    // 校验租户合法（存在/未停用/未过期），供 Guard、登录复用
    public static function validTenant(int $tenantId): void
    {
        // 系统租户（平台超管）始终合法
        if ($tenantId === self::PACKAGE_ID_SYSTEM) {
            return;
        }
        $tenant = Db::table('sys_tenant')->where('tenant_id', $tenantId)->where('del_flag', '0')->first();
        if (!$tenant) {
            throw BizErrors::bizError('TENANT_NOT_EXIST');
        }
        if ($tenant->status === '1') {
            throw BizErrors::bizError('TENANT_DISABLED', ['name' => $tenant->name]);
        }
        // DB 存 UTC，进程时区是 Asia/Shanghai，故按 UTC 解析过期时间再与当前 UTC 比较，避免 8h 偏移
        if (!empty($tenant->expire_time) && strtotime($tenant->expire_time . ' UTC') < time()) {
            throw BizErrors::bizError('TENANT_EXPIRED', ['name' => $tenant->name]);
        }
    }

    // 启用租户列表（登录页下拉，公开）：仅 tenantId/name，del_flag=0 status=0，order create_time asc
    public static function getSimpleList(): array
    {
        $rows = Db::table('sys_tenant')
            ->where('del_flag', '0')->where('status', '0')
            ->orderBy('create_time', 'asc')
            ->get(['tenant_id', 'name'])->all();
        return array_map(fn ($r) => ['tenantId' => $r->tenant_id, 'name' => $r->name], $rows);
    }

    // 按绑定域名定位启用租户编号（登录页按域名自动选租户，公开）
    public static function getTenantIdByWebsite(?string $website): ?int
    {
        if (!$website) {
            return null;
        }
        $row = Db::table('sys_tenant')
            ->where('website', $website)->where('del_flag', '0')->where('status', '0')
            ->orderBy('tenant_id', 'asc')
            ->first(['tenant_id']);
        return $row ? (int) $row->tenant_id : null;
    }

    // 按租户名定位启用租户编号（登录页按名取号，公开）
    public static function getTenantIdByName(?string $name): ?int
    {
        if (!$name) {
            return null;
        }
        $row = Db::table('sys_tenant')
            ->where('name', $name)->where('del_flag', '0')->where('status', '0')
            ->first(['tenant_id']);
        return $row ? (int) $row->tenant_id : null;
    }

    // 全部启用租户编号（定时任务按租户遍历用），等价芋道 getTenantIdList
    public static function getTenantIdList(): array
    {
        $rows = Db::table('sys_tenant')->where('del_flag', '0')->where('status', '0')->get(['tenant_id'])->all();
        return array_map(fn ($r) => (int) $r->tenant_id, $rows);
    }

    // 某租户套餐可用菜单编号；系统租户(0)返回 null 表示不受套餐限制（供角色菜单约束/菜单树过滤）
    public static function getTenantAllowedMenuIds(int $tenantId): ?array
    {
        if ($tenantId === 0) {
            return null;
        }
        $tenant = Db::table('sys_tenant')->where('tenant_id', $tenantId)->where('del_flag', '0')->first(['package_id']);
        if (!$tenant) {
            return [];
        }
        $pkg = TenantPackageService::findById((int) $tenant->package_id);
        return $pkg ? $pkg['menuIds'] : [];
    }

    // 租户自助注册：受系统配置开关与默认套餐控制，复用 createTenant 建租户+管理员（公开）
    public static function registerTenant(array $dto): int
    {
        $enabled = ConfigService::lazyFindByConfigKey('tenant_register_enabled');
        if ($enabled !== 'true' && $enabled !== '1' && $enabled !== 'Y') {
            throw new ApiException('租户注册未开放');
        }
        // 防滥用：自助注册必须通过图形验证码（uuid+code），配合路由层限流
        AuthService::checkImgCaptcha($dto['uuid'] ?? null, $dto['code'] ?? null);
        $packageIdStr = ConfigService::lazyFindByConfigKey('tenant_register_package_id');
        $packageId = (int) $packageIdStr;
        if ($packageIdStr === '' || !is_numeric($packageIdStr) || $packageId <= 0) {
            throw new ApiException('租户注册套餐未配置');
        }
        return self::createTenant([
            'name' => $dto['name'],
            'contactName' => $dto['contactName'] ?? '',
            'contactMobile' => $dto['contactMobile'] ?? '',
            'website' => null,
            'status' => '0',
            'packageId' => $packageId,
            'expireTime' => null,
            'accountCount' => 0,
            'username' => $dto['username'],
            'password' => $dto['password'],
        ], 'register');
    }

    // 新增租户：建租户 -> 在租户上下文内建管理员角色 + 管理员用户 -> 回填 contactUserId
    public static function createTenant(array $dto, string $createBy): int
    {
        self::validNameDuplicate($dto['name']);
        self::validWebsiteDuplicate($dto['website'] ?? '');
        $pkg = TenantPackageService::validPackage((int) $dto['packageId']);

        $now = gmdate('Y-m-d H:i:s');
        // 1. 建租户记录
        try {
            $tenantId = (int) Db::table('sys_tenant')->insertGetId([
                'name' => $dto['name'],
                'contact_name' => $dto['contactName'] ?? '',
                'contact_mobile' => $dto['contactMobile'] ?? '',
                'website' => empty($dto['website']) ? null : $dto['website'],
                'status' => $dto['status'] ?? '0',
                'package_id' => (int) $dto['packageId'],
                'expire_time' => $dto['expireTime'] ?? null,
                'account_count' => (int) ($dto['accountCount'] ?? 0),
                'del_flag' => '0',
                'create_by' => $createBy,
                'update_by' => $createBy,
                'create_time' => $now,
                'update_time' => $now,
            ]);
        } catch (\Illuminate\Database\QueryException $e) {
            // 并发下应用层 validWebsiteDuplicate 漏判时，由 DB 唯一索引(uk_website)兜底，转友好提示
            if (($e->errorInfo[1] ?? null) === 1062) {
                throw new ApiException('该域名已被其他租户绑定，请更换');
            }
            throw $e;
        }

        // 2. 在新租户上下文内建管理员角色 + 用户（隔离表写入自动落 tenant_id=tenantId）
        TenantContext::runWithTenant($tenantId, function () use ($dto, $pkg, $createBy, $tenantId, $now) {
            $menuIds = self::validMenuIds($pkg['menuIds']);
            // 管理员角色：用 tenant_admin 而非 admin（admin 会被授予 *:*:* 全局旁路），权限由套餐菜单计算
            $roleId = (int) Db::table('sys_role')->insertGetId([
                'role_name' => '租户管理员',
                'role_key' => 'tenant_admin',
                'role_sort' => 0,
                'data_scope' => '1',
                'menu_check_strictly' => 1,
                'dept_check_strictly' => 1,
                'status' => '0',
                'del_flag' => '0',
                'tenant_id' => $tenantId,
                'remark' => '系统自动生成',
                'create_by' => $createBy,
                'update_by' => $createBy,
                'create_time' => $now,
                'update_time' => $now,
            ]);
            // 角色-菜单关联：批量插 sys_role_menu
            self::batchInsertJunction('sys_role_menu', 'role_id', 'menu_id', $roleId, $menuIds);

            // 管理员用户：密码 bcrypt（与各端共存可登录）
            $userId = (int) Db::table('sys_user')->insertGetId([
                'user_name' => $dto['username'],
                'nick_name' => $dto['username'],
                'user_type' => '00',
                'password' => Crypto::hashBcrypt($dto['password']),
                'salt' => '',
                'status' => '0',
                'del_flag' => '0',
                'tenant_id' => $tenantId,
                'allow_multi_session' => 0,
                'create_by' => $createBy,
                'update_by' => $createBy,
                'create_time' => $now,
                'update_time' => $now,
            ]);
            // 用户-角色关联：批量插 sys_user_role
            self::batchInsertJunction('sys_user_role', 'user_id', 'role_id', $userId, [$roleId]);

            // 3. 回填租户管理员用户编号
            Db::table('sys_tenant')->where('tenant_id', $tenantId)->update([
                'contact_user_id' => $userId,
                'update_time' => gmdate('Y-m-d H:i:s'),
            ]);
        });
        return $tenantId;
    }

    // 编辑租户；套餐变化时级联更新该租户角色权限
    public static function updateTenant(array $dto, string $updateBy): void
    {
        $tenantId = (int) $dto['tenantId'];
        $old = Db::table('sys_tenant')->where('tenant_id', $tenantId)->where('del_flag', '0')->first();
        if (!$old) {
            throw new ApiException('租户不存在');
        }
        if ((int) $old->package_id === self::PACKAGE_ID_SYSTEM) {
            throw new ApiException('系统租户不允许修改');
        }
        self::validNameDuplicate($dto['name'], $tenantId);
        self::validWebsiteDuplicate($dto['website'] ?? '', $tenantId);
        $pkg = TenantPackageService::validPackage((int) $dto['packageId']);
        try {
            Db::table('sys_tenant')->where('tenant_id', $tenantId)->update([
                'name' => $dto['name'],
                'contact_name' => $dto['contactName'] ?? '',
                'contact_mobile' => $dto['contactMobile'] ?? '',
                'website' => empty($dto['website']) ? null : $dto['website'],
                'status' => $dto['status'] ?? '0',
                'package_id' => (int) $dto['packageId'],
                'expire_time' => $dto['expireTime'] ?? null,
                'account_count' => (int) ($dto['accountCount'] ?? 0),
                'update_by' => $updateBy,
                'update_time' => gmdate('Y-m-d H:i:s'),
            ]);
        } catch (\Illuminate\Database\QueryException $e) {
            // 并发下应用层 validWebsiteDuplicate 漏判时，由 DB 唯一索引(uk_website)兜底，转友好提示
            if (($e->errorInfo[1] ?? null) === 1062) {
                throw new ApiException('该域名已被其他租户绑定，请更换');
            }
            throw $e;
        }
        if ((int) $old->package_id !== (int) $dto['packageId']) {
            self::updateTenantRoleMenu($tenantId, $pkg['menuIds']);
        }
    }

    // 删除租户（系统租户禁删），软删除单条 UPDATE
    public static function deleteTenant(array $tenantIds, string $updateBy): void
    {
        $ids = array_values(array_filter(array_map('intval', $tenantIds), fn ($v) => $v >= 0));
        if (!$ids) {
            return;
        }
        foreach ($ids as $tenantId) {
            $tenant = Db::table('sys_tenant')->where('tenant_id', $tenantId)->where('del_flag', '0')->first(['package_id']);
            if ($tenant && (int) $tenant->package_id === self::PACKAGE_ID_SYSTEM) {
                throw new ApiException('系统租户不允许删除');
            }
        }
        Db::table('sys_tenant')->whereIn('tenant_id', $ids)->update([
            'del_flag' => '2',
            'update_by' => $updateBy,
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
    }

    // 套餐菜单变更时级联更新某租户角色权限：管理员角色替换为套餐菜单，其他角色取交集
    public static function updateTenantRoleMenu(int $tenantId, array $menuIds): void
    {
        TenantContext::runWithTenant($tenantId, function () use ($tenantId, $menuIds) {
            $validMenuIds = self::validMenuIds($menuIds);
            $roles = Db::table('sys_role')->where('tenant_id', $tenantId)->where('del_flag', '0')->get(['role_id', 'role_key'])->all();
            foreach ($roles as $role) {
                $roleId = (int) $role->role_id;
                if ($role->role_key === 'tenant_admin') {
                    // 管理员角色：替换为套餐全部菜单
                    $newMenus = $validMenuIds;
                } else {
                    // 其他角色：现有菜单与套餐菜单取交集（剔除被回收的）
                    $current = self::roleMenuIds($roleId);
                    $newMenus = array_values(array_filter($current, fn ($m) => in_array($m, $menuIds, true)));
                }
                // 先清后批量插（等价 NestJS save() 的菜单 diff）
                Db::table('sys_role_menu')->where('role_id', $roleId)->delete();
                self::batchInsertJunction('sys_role_menu', 'role_id', 'menu_id', $roleId, $newMenus);
                Db::table('sys_role')->where('role_id', $roleId)->update([
                    'update_time' => gmdate('Y-m-d H:i:s'),
                ]);
            }
        });
    }

    // 套餐菜单变更入口，供 package service 级联回调：更新所有用该套餐的租户
    public static function onPackageMenuChange(int $packageId, array $menuIds): void
    {
        $tenants = Db::table('sys_tenant')->where('package_id', $packageId)->where('del_flag', '0')->get(['tenant_id'])->all();
        foreach ($tenants as $tenant) {
            self::updateTenantRoleMenu((int) $tenant->tenant_id, $menuIds);
        }
    }

    // 统计仍在使用某套餐的租户数（删除套餐前校验，防悬空 package_id）
    public static function countByPackageId(int $packageId): int
    {
        return (int) Db::table('sys_tenant')->where('package_id', $packageId)->where('del_flag', '0')->count();
    }

    // 分页查询租户：del_flag=0 + name 模糊 + status 精确，order create_time asc
    public static function list(array $filter, int $skip, int $take): array
    {
        $build = function () use ($filter) {
            $q = Db::table('sys_tenant')->where('del_flag', '0');
            if (!empty($filter['name'])) {
                $q->where('name', 'like', '%' . $filter['name'] . '%');
            }
            if (!empty($filter['status'])) {
                $q->where('status', $filter['status']);
            }
            return $q;
        };
        $total = (int) $build()->count();
        if ($take <= 0) {
            return ['rows' => [], 'total' => $total];
        }
        $rows = $build()->orderBy('create_time', 'asc')->offset($skip)->limit($take)->get(self::DETAIL_COLS)->all();
        return ['rows' => array_map([self::class, 'mapRow'], $rows), 'total' => $total];
    }

    // 通过 id 查询（del_flag=0），不存在返回 null
    public static function findById(int $tenantId): ?array
    {
        $row = Db::table('sys_tenant')->where('tenant_id', $tenantId)->where('del_flag', '0')->first(self::DETAIL_COLS);
        return $row ? self::mapRow($row) : null;
    }

    // 租户名查重，excludeId 存在则排除自身
    private static function validNameDuplicate(string $name, ?int $excludeId = null): void
    {
        $exist = Db::table('sys_tenant')->where('name', $name)->where('del_flag', '0')->first(['tenant_id']);
        if ($exist && (int) $exist->tenant_id !== $excludeId) {
            throw new ApiException('租户名已存在，请更换');
        }
    }

    // 校验绑定域名唯一（空域名不参与，允许多租户不绑定）；防止域名定位路由到任意租户
    private static function validWebsiteDuplicate(?string $website, ?int $excludeId = null): void
    {
        if (!$website) {
            return;
        }
        $exist = Db::table('sys_tenant')->where('website', $website)->where('del_flag', '0')->first(['tenant_id']);
        if ($exist && (int) $exist->tenant_id !== $excludeId) {
            throw new ApiException('该域名已被其他租户绑定，请更换');
        }
    }

    // 取套餐菜单中真实存在的 menu_id（对齐 NestJS menuService.listByIdArr）
    private static function validMenuIds(array $menuIds): array
    {
        $ids = array_values(array_filter(array_map('intval', $menuIds), fn ($v) => $v > 0));
        if (!$ids) {
            return [];
        }
        $rows = Db::table('sys_menu')->whereIn('menu_id', $ids)->get(['menu_id'])->all();
        return array_map(fn ($r) => (int) $r->menu_id, $rows);
    }

    // 某角色当前关联的 menu_id 列表
    private static function roleMenuIds(int $roleId): array
    {
        $rows = Db::table('sys_role_menu')->where('role_id', $roleId)->get(['menu_id'])->all();
        return array_map(fn ($r) => (int) $r->menu_id, $rows);
    }

    // 批量插入关联表（去空 + 1000 分片防超 max_allowed_packet），对齐项目批量写入规范
    private static function batchInsertJunction(string $table, string $leftCol, string $rightCol, int $leftId, array $rightIds): void
    {
        $ids = array_values(array_unique(array_filter(array_map('intval', $rightIds), fn ($v) => $v > 0)));
        if (!$ids) {
            return;
        }
        foreach (array_chunk($ids, 1000) as $chunk) {
            $rows = array_map(fn ($rid) => [$leftCol => $leftId, $rightCol => $rid], $chunk);
            Db::table($table)->insert($rows);
        }
    }

    // DB 行 -> JSON：列名 camelCase，时间转 ISO-8601 UTC
    private static function mapRow(object $row): array
    {
        return [
            'tenantId' => $row->tenant_id,
            'name' => $row->name,
            'contactName' => $row->contact_name,
            'contactMobile' => $row->contact_mobile,
            'website' => $row->website,
            'contactUserId' => $row->contact_user_id,
            'status' => $row->status,
            'packageId' => $row->package_id,
            'expireTime' => self::toIso($row->expire_time),
            'accountCount' => $row->account_count,
            'delFlag' => $row->del_flag,
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
        ];
    }

    // MySQL datetime（UTC）-> ISO-8601 毫秒 + Z（与各模块 toIso 一致）
    private static function toIso(?string $dt): ?string
    {
        if (!$dt) {
            return null;
        }
        $t = strtotime($dt . ' UTC');
        $ms = 0;
        if (str_contains($dt, '.')) {
            $frac = substr(strrchr($dt, '.'), 1);
            $ms = (int) substr(str_pad($frac, 3, '0'), 0, 3);
        }
        return gmdate('Y-m-d\TH:i:s', $t) . sprintf('.%03dZ', $ms);
    }
}
