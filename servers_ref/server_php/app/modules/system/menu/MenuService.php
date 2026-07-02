<?php

namespace app\modules\system\menu;

use support\Db;
use app\common\Tree;
use app\common\ApiException;
use app\common\SessionCache;
use app\modules\system\tenant\TenantContext;
use app\modules\system\tenant\TenantService;

// 菜单服务（对齐 NestJS MenuService：CRUD + 权限聚合 + getRouters 构树）
class MenuService
{
    // 菜单列表（扁平，前端建树）。menuName 模糊，status 精确（空串不过滤）
    public static function list(string $menuName, string $status): array
    {
        $q = Db::table('sys_menu')->selectRaw('menu_id as menuId, create_time as createTime, menu_name as menuName, order_num as orderNum, status, perms, icon, component, menu_type as menuType, ifnull(parent_menu_id,0) as parentId');
        if ($menuName !== '') {
            $q->where('menu_name', 'like', '%' . $menuName . '%');
        }
        if ($status !== '') {
            $q->where('status', $status);
        }
        $rows = $q->orderBy('order_num')->orderBy('create_time')->get();
        return array_map(fn ($r) => (array) $r, $rows->all());
    }

    // 通过 id 查询单条详情；找不到返回 null（对齐 NestJS data:null）
    public static function findRawById(int $menuId): ?array
    {
        $r = Db::table('sys_menu')
            ->selectRaw('menu_id as menuId, create_time as createTime, menu_name as menuName, order_num as orderNum, status, perms, icon, component, menu_type as menuType, is_frame as isFrame, is_cache as isCache, visible, path, query, ifnull(parent_menu_id,0) as parentId')
            ->where('menu_id', $menuId)
            ->first();
        return $r ? (array) $r : null;
    }

    // 查询除自己(包括子类)外的菜单列表。mpath 含 .menuId. 的（自身或后代）排除
    public static function outList(int $menuId): array
    {
        $rows = Db::table('sys_menu')
            ->selectRaw('menu_id as menuId, create_time as createTime, menu_name as menuName, order_num as orderNum, status, perms, icon, component, menu_type as menuType, ifnull(parent_menu_id,0) as parentId')
            ->whereRaw("concat('.',mpath) not like ?", ['%.' . $menuId . '.%'])
            ->get();
        return array_map(fn ($r) => (array) $r, $rows->all());
    }

    // 通过 parentId 查询其所有孩子（删除前校验用）
    public static function findChildsByParentId(int $parentId): array
    {
        return Db::table('sys_menu')->where('parent_menu_id', $parentId)->get()->all();
    }

    // 删除菜单：先解除角色关联，再删菜单（无 FK 级联，2 条 SQL），删后失效相关用户登录态
    public static function delete(int $menuId): void
    {
        $menu = Db::table('sys_menu')->where('menu_id', $menuId)->first();
        if (!$menu) {
            return;
        }
        // 解绑角色关联前先取受影响用户，删除后失效其登录态
        $affectedUserIds = self::findUserIdsByMenuId($menuId);
        Db::transaction(function () use ($menuId) {
            Db::table('sys_role_menu')->where('menu_id', $menuId)->delete();
            Db::table('sys_menu')->where('menu_id', $menuId)->delete();
        });
        SessionCache::clearUserSessionCacheBatch($affectedUserIds);
    }

    // 新增或编辑菜单（含 mpath 手工维护 + 自挂载守卫，对齐 TypeORM materialized-path 语义）
    public static function addOrUpdate(array $body): void
    {
        $parentId = (int) ($body['parentId'] ?? 0);
        $parentMpath = '';
        if ($parentId) {
            $parent = Db::table('sys_menu')->where('menu_id', $parentId)->first();
            if (!$parent) {
                throw new ApiException('父菜单不存在');
            }
            $parentMpath = (string) ($parent->mpath ?? '');
        }
        $now = gmdate('Y-m-d H:i:s');
        $menuId = isset($body['menuId']) ? (int) $body['menuId'] : 0;
        if ($menuId) {
            self::updateMenu($menuId, $parentId, $parentMpath, $body, $now);
            // 编辑菜单(perms/状态等)影响已分配该菜单的角色，失效相关用户登录态；新增菜单无关联角色，无需处理
            SessionCache::clearUserSessionCacheBatch(self::findUserIdsByMenuId($menuId));
        } else {
            self::insertMenu($parentId, $parentMpath, $body, $now);
        }
    }

    // INSERT：先插入取得新 id，再回写 mpath = 父mpath + 新id + '.'
    private static function insertMenu(int $parentId, string $parentMpath, array $body, string $now): void
    {
        Db::transaction(function () use ($parentId, $parentMpath, $body, $now) {
            $row = self::toRow($body, $parentId);
            $row['create_time'] = $now;
            $row['update_time'] = $now;
            $row['mpath'] = '';
            $menuId = Db::table('sys_menu')->insertGetId($row);
            Db::table('sys_menu')->where('menu_id', $menuId)->update(['mpath' => $parentMpath . $menuId . '.']);
        });
    }

    // UPDATE：父变更时重算自身 mpath 并级联 REPLACE 后代 mpath；自挂载守卫
    private static function updateMenu(int $menuId, int $parentId, string $parentMpath, array $body, string $now): void
    {
        $self = Db::table('sys_menu')->where('menu_id', $menuId)->first();
        if (!$self) {
            throw new ApiException('菜单不存在');
        }
        $oldMpath = (string) ($self->mpath ?? '');
        $newMpath = $parentMpath . $menuId . '.';
        // 不能挂到自身或子菜单下
        if ($parentId && str_contains('.' . $parentMpath, '.' . $menuId . '.')) {
            throw new ApiException('不能将菜单挂载到自身或其子菜单下');
        }
        Db::transaction(function () use ($menuId, $parentId, $body, $now, $oldMpath, $newMpath) {
            $row = self::toRow($body, $parentId);
            $row['update_time'] = $now;
            $row['mpath'] = $newMpath;
            Db::table('sys_menu')->where('menu_id', $menuId)->update($row);
            // 级联更新后代 mpath（旧前缀替换为新前缀）
            if ($oldMpath !== '' && $oldMpath !== $newMpath) {
                Db::table('sys_menu')
                    ->where('mpath', 'like', $oldMpath . '%')
                    ->where('menu_id', '!=', $menuId)
                    ->update(['mpath' => Db::raw('REPLACE(mpath, ' . self::quote($oldMpath) . ', ' . self::quote($newMpath) . ')')]);
            }
        });
    }

    // SQL 字面量转义（mpath 级联 REPLACE 用，对齐 DeptService）
    private static function quote(string $s): string
    {
        return "'" . str_replace("'", "''", $s) . "'";
    }

    // 业务字段 -> 物理列（含空值/默认值与 parent_menu_id NULL 处理）
    private static function toRow(array $body, int $parentId): array
    {
        $row = [
            'menu_name' => (string) ($body['menuName'] ?? ''),
            'order_num' => (int) ($body['orderNum'] ?? 0),
            'path' => (string) ($body['path'] ?? ''),
            'component' => self::nullable($body['component'] ?? null),
            'query' => self::nullable($body['query'] ?? null),
            'is_frame' => isset($body['isFrame']) ? (int) $body['isFrame'] : 1,
            'is_cache' => isset($body['isCache']) ? (string) $body['isCache'] : '0',
            'menu_type' => (string) ($body['menuType'] ?? ''),
            'visible' => isset($body['visible']) ? (string) $body['visible'] : '0',
            'status' => isset($body['status']) ? (string) $body['status'] : '0',
            'perms' => self::nullable($body['perms'] ?? null),
            'icon' => isset($body['icon']) && $body['icon'] !== '' ? (string) $body['icon'] : '#',
            'remark' => (string) ($body['remark'] ?? ''),
            'parent_menu_id' => $parentId ?: null,
        ];
        if (isset($body['createBy'])) {
            $row['create_by'] = (string) $body['createBy'];
        }
        if (isset($body['updateBy'])) {
            $row['update_by'] = (string) $body['updateBy'];
        }
        return $row;
    }

    // 空串/null 归一为 null（component/query/perms 可空列）
    private static function nullable($v): ?string
    {
        return ($v === null || $v === '') ? null : (string) $v;
    }

    // 查询菜单树结构（id/label/parentId）。租户管理员只见套餐内菜单（保留含套餐菜单的祖先）
    public static function treeselect(): array
    {
        $rows = Db::table('sys_menu')
            ->selectRaw('menu_id as id, menu_name as label, parent_menu_id as parentId')
            ->orderBy('order_num')
            ->get();
        $arr = array_map(fn ($r) => ['id' => $r->id, 'label' => $r->label, 'parentId' => $r->parentId], $rows->all());
        $tree = Tree::handle($arr);
        // 系统租户/关闭多租户不裁剪；租户管理员按套餐 menuIds 裁剪
        $allowed = self::currentTenantAllowedMenuIds();
        return $allowed === null ? $tree : self::pruneTree($tree, array_flip(array_map('intval', $allowed)));
    }

    // 当前租户套餐可用菜单编号；系统租户(0)/忽略/关闭返回 null=不限（对齐 NestJS currentTenantAllowedMenuIds）
    private static function currentTenantAllowedMenuIds(): ?array
    {
        if (TenantContext::isIgnore() || !TenantContext::isEnabled()) {
            return null;
        }
        $tenantId = TenantContext::getTenantId();
        if ($tenantId === null || $tenantId === 0) {
            return null;
        }
        return TenantService::getTenantAllowedMenuIds($tenantId);
    }

    // 按允许集裁剪菜单树：节点自身在集合内或有保留子节点则保留
    private static function pruneTree(array $nodes, array $allowedSet): array
    {
        $result = [];
        foreach ($nodes as $node) {
            $children = !empty($node['children']) ? self::pruneTree($node['children'], $allowedSet) : [];
            if (isset($allowedSet[(int) $node['id']]) || $children) {
                $node['children'] = $children;
                $result[] = $node;
            }
        }
        return $result;
    }

    // 查持有该菜单(含子树)的角色下所有用户 id（菜单变更后失效其登录态用，对齐 NestJS findUserIdsByMenuId）
    private static function findUserIdsByMenuId(int $menuId): array
    {
        $rows = Db::select(
            "SELECT DISTINCT ur.user_id FROM sys_menu m
             JOIN sys_role_menu rm ON rm.menu_id = m.menu_id
             JOIN sys_user_role ur ON ur.role_id = rm.role_id
             WHERE m.menu_id = ? OR concat('.', m.mpath) LIKE ?",
            [$menuId, '%.' . $menuId . '.%']
        );
        return array_map(fn ($r) => (int) $r->user_id, $rows);
    }

    // 角色的菜单选中 keys；menu_check_strictly 时只保留叶子（父子联动）
    public static function getCheckedKeys(int $roleId): array
    {
        $rows = Db::table('sys_menu as menu')
            ->join('sys_role_menu', 'menu.menu_id', '=', 'sys_role_menu.menu_id')
            ->join('sys_role as role', 'role.role_id', '=', 'sys_role_menu.role_id')
            ->where('role.role_id', $roleId)
            ->where('role.del_flag', '0')
            ->get(['menu.menu_id as menuId', 'menu.mpath as mpath', 'role.menu_check_strictly as menuCheckStrictly'])
            ->all();
        if (!$rows) {
            return [];
        }
        $menuCheckStrictly = $rows[0]->menuCheckStrictly;
        if ($menuCheckStrictly) {
            // 丢弃存在后代也被选中的祖先节点，只留叶子
            $rows = array_filter($rows, function ($m) use ($rows) {
                foreach ($rows as $sub) {
                    if ($m->menuId !== $sub->menuId && str_contains('.' . $sub->mpath, '.' . $m->menuId . '.')) {
                        return false;
                    }
                }
                return true;
            });
        }
        return array_values(array_map(fn ($m) => $m->menuId, $rows));
    }

    // 角色数组 -> 全部权限标识（admin 在上层走 *:*:* 旁路）
    public static function getAllPermissionsByRoles(array $roleIds): array
    {
        if (!$roleIds) {
            return [];
        }
        $rows = Db::table('sys_menu as menu')
            ->join('sys_role_menu', 'menu.menu_id', '=', 'sys_role_menu.menu_id')
            ->join('sys_role as role', 'role.role_id', '=', 'sys_role_menu.role_id')
            ->where('role.del_flag', '0')
            ->where('role.status', '0')
            ->whereIn('role.role_id', $roleIds)
            ->whereNotNull('menu.perms')
            ->where('menu.perms', '!=', '')
            ->distinct()
            ->pluck('menu.perms')
            ->all();
        return array_values(array_unique($rows));
    }

    // 角色 -> 前端路由树（对齐 NestJS getMenuList + createRouterTree）
    public static function getMenuList(bool $isAdmin, array $roleIds): array
    {
        $cols = ['menu.menu_id', 'menu.menu_name', 'menu.order_num', 'menu.status', 'menu.perms', 'menu.icon',
            'menu.component', 'menu.menu_type', 'menu.is_frame', 'menu.is_cache', 'menu.visible', 'menu.path',
            'menu.query', 'menu.parent_menu_id', 'menu.mpath'];
        $q = Db::table('sys_menu as menu')->whereIn('menu.menu_type', ['M', 'C']);
        if (!$isAdmin && $roleIds) {
            $q->join('sys_role_menu', 'menu.menu_id', '=', 'sys_role_menu.menu_id')
                ->join('sys_role as role', 'role.role_id', '=', 'sys_role_menu.role_id')
                ->where('role.del_flag', '0')->where('role.status', '0')
                ->whereIn('role.role_id', $roleIds);
        }
        $rows = $q->orderBy('menu.order_num')->get();

        // 停用菜单 id（任一祖先停用则不出现）
        $disabled = array_map('strval', Db::table('sys_menu')->where('status', '1')->pluck('menu_id')->all());
        $disabledSet = array_flip($disabled);

        $seen = [];
        $menus = [];
        foreach ($rows as $r) {
            if (isset($seen[$r->menu_id])) {
                continue;
            }
            $seen[$r->menu_id] = true;
            $segments = array_filter(explode('.', (string) ($r->mpath ?? '')), fn ($s) => $s !== '');
            $blocked = false;
            foreach ($segments as $s) {
                if (isset($disabledSet[$s])) {
                    $blocked = true;
                    break;
                }
            }
            if ($blocked) {
                continue;
            }
            $menus[] = [
                'menuId' => $r->menu_id, 'menuName' => $r->menu_name, 'orderNum' => $r->order_num, 'status' => $r->status,
                'perms' => $r->perms, 'icon' => $r->icon, 'component' => $r->component, 'menuType' => $r->menu_type,
                'isFrame' => $r->is_frame, 'isCache' => $r->is_cache, 'visible' => $r->visible, 'path' => $r->path ?? '',
                'query' => $r->query, 'parentId' => $r->parent_menu_id ?? 0,
            ];
        }

        $menuTreeList = [];
        foreach (Tree::handle($menus, 'menuId', 'parentId') as $item) {
            if (($item['parentId'] ?? 0) == 0) {
                if (($item['menuType'] ?? '') === 'C') {
                    $menuTreeList[] = ['component' => 'Layout', 'hidden' => false, 'path' => '/', 'visible' => '0', 'children' => [$item]];
                } else {
                    $item['path'] = '/' . ($item['path'] ?? '');
                    $menuTreeList[] = $item;
                }
            }
        }
        return self::createRouterTree($menuTreeList);
    }

    private static function firstToUpper(string $path): string
    {
        $s = trim(preg_replace('#^/#', '', $path, 1));
        if ($s === '') {
            return '';
        }
        $low = strtolower($s);
        return strtoupper(substr($low, 0, 1)) . substr($low, 1);
    }

    private static function createRouterTree(array $items): array
    {
        $result = [];
        foreach ($items as $item) {
            $path = $item['path'] ?? '';
            $menuType = $item['menuType'] ?? null;
            $isFrame = $item['isFrame'] ?? null;
            $isCache = $item['isCache'] ?? null;
            $router = [];
            $name = self::firstToUpper($path);
            if ($name !== '') {
                $router['name'] = $name;
            }
            $router['hidden'] = ($item['visible'] ?? '') === '0' ? false : true;
            if ($menuType === 'M' && (int) $isFrame === 1) {
                $router['redirect'] = 'noRedirect';
            }
            $router['component'] = $menuType === 'M' ? (str_contains($path, '/') ? 'Layout' : 'ParentView') : ($item['component'] ?? null);
            if ($menuType === 'M') {
                $router['alwaysShow'] = true;
            }
            $router['path'] = $path;
            $router['meta'] = [
                'title' => $item['menuName'] ?? null,
                'icon' => $item['icon'] ?? null,
                'noCache' => (string) $isCache === '0' ? false : true,
                'link' => (int) $isFrame === 0 ? ($item['component'] ?? null) : null,
            ];
            if (!empty($item['children'])) {
                $router['children'] = self::createRouterTree($item['children']);
            }
            $result[] = $router;
        }
        return $result;
    }
}
