<?php

namespace app\modules\system\tenant;

use support\Db;
use app\common\ApiException;

// 租户套餐服务：静态方法 + query builder，无 ORM 关系。逐行对齐 NestJS TenantPackageService
// 套餐表 sys_tenant_package 自身不隔离（@TenantIgnore），仅平台超管操作
class TenantPackageService
{
    // 详情/列表全列（version 在 NestJS @VersionColumn select:false，不返回）
    private const DETAIL_COLS = ['package_id', 'name', 'status', 'menu_ids', 'del_flag',
        'create_time', 'update_time', 'create_by', 'update_by', 'remark'];

    // 新增套餐：查重 -> 显式写时间戳（createBy/updateBy 不设，对齐 NestJS Object.assign(new,dto)）
    public static function addPackage(array $dto): void
    {
        self::validNameDuplicate($dto['name']);
        $now = gmdate('Y-m-d H:i:s');
        Db::table('sys_tenant_package')->insert([
            'name' => $dto['name'],
            'status' => $dto['status'] ?? '0',
            'menu_ids' => json_encode(self::normalizeMenuIds($dto['menuIds'] ?? [])),
            'del_flag' => '0',
            'remark' => $dto['remark'] ?? '',
            'create_time' => $now,
            'update_time' => $now,
        ]);
    }

    // 编辑套餐：菜单变化（排序后比对）时回调级联更新该套餐下所有租户角色权限
    public static function updatePackage(array $dto, ?callable $onMenuChange): void
    {
        $old = self::findById((int) $dto['packageId']);
        if (!$old) {
            throw new ApiException('套餐不存在');
        }
        self::validNameDuplicate($dto['name'], (int) $dto['packageId']);
        $newMenuIds = self::normalizeMenuIds($dto['menuIds'] ?? []);
        $oldMenuIds = self::normalizeMenuIds($old['menuIds'] ?? []);
        $a = $oldMenuIds;
        $b = $newMenuIds;
        sort($a);
        sort($b);
        $menuChanged = json_encode($a) !== json_encode($b);
        Db::table('sys_tenant_package')->where('package_id', (int) $dto['packageId'])->update([
            'name' => $dto['name'],
            'status' => $dto['status'] ?? '0',
            'menu_ids' => json_encode($newMenuIds),
            'remark' => $dto['remark'] ?? '',
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
        if ($menuChanged && $onMenuChange) {
            $onMenuChange((int) $dto['packageId'], $newMenuIds);
        }
    }

    // 分页查询套餐：del_flag=0 + name 模糊 + status 精确，order create_time asc
    public static function list(array $filter, int $skip, int $take): array
    {
        $build = function () use ($filter) {
            $q = Db::table('sys_tenant_package')->where('del_flag', '0');
            if (!empty($filter['name'])) {
                $q->where('name', 'like', '%' . $filter['name'] . '%');
            }
            if (!empty($filter['status'])) {
                $q->where('status', $filter['status']);
            }
            return $q;
        };
        $total = (int) $build()->count();
        // take=0 复刻 TypeORM LIMIT 0：直接返回空，count 已取真实值
        if ($take <= 0) {
            return ['rows' => [], 'total' => $total];
        }
        $rows = $build()->orderBy('create_time', 'asc')->offset($skip)->limit($take)->get(self::DETAIL_COLS)->all();
        return ['rows' => array_map([self::class, 'mapRow'], $rows), 'total' => $total];
    }

    // 启用套餐列表（新增/编辑租户时下拉用）：仅 packageId/name，del_flag=0 status=0，order create_time asc
    public static function listEnabled(): array
    {
        $rows = Db::table('sys_tenant_package')
            ->where('del_flag', '0')->where('status', '0')
            ->orderBy('create_time', 'asc')
            ->get(['package_id', 'name'])->all();
        return array_map(fn ($r) => ['packageId' => $r->package_id, 'name' => $r->name], $rows);
    }

    // 通过 id 查询（del_flag=0），不存在返回 null（对齐 NestJS findById）
    public static function findById(int $packageId): ?array
    {
        $row = Db::table('sys_tenant_package')
            ->where('package_id', $packageId)->where('del_flag', '0')
            ->first(self::DETAIL_COLS);
        return $row ? self::mapRow($row) : null;
    }

    // 校验套餐合法（存在/未停用），返回套餐
    public static function validPackage(int $packageId): array
    {
        $pkg = self::findById($packageId);
        if (!$pkg) {
            throw new ApiException('租户套餐不存在');
        }
        if ($pkg['status'] === '1') {
            throw new ApiException("套餐【{$pkg['name']}】已被停用");
        }
        return $pkg;
    }

    // 删除套餐：删除前逐个校验无租户在用（防悬空 package_id），软删除单条 UPDATE
    public static function delete(array $packageIds, string $updateBy, callable $countInUse): void
    {
        $ids = array_values(array_filter(array_map('intval', $packageIds), fn ($v) => $v > 0));
        if (!$ids) {
            return;
        }
        foreach ($ids as $packageId) {
            $used = (int) $countInUse($packageId);
            if ($used > 0) {
                $pkg = self::findById($packageId);
                $name = $pkg ? $pkg['name'] : $packageId;
                throw new ApiException("套餐【{$name}】仍被 {$used} 个租户使用，无法删除");
            }
        }
        Db::table('sys_tenant_package')->whereIn('package_id', $ids)->update([
            'del_flag' => '2',
            'update_by' => $updateBy,
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
    }

    // 套餐名查重，excludeId 存在则排除自身（对齐 NestJS validNameDuplicate）
    private static function validNameDuplicate(string $name, ?int $excludeId = null): void
    {
        $exist = Db::table('sys_tenant_package')->where('name', $name)->where('del_flag', '0')->first(['package_id']);
        if ($exist && (int) $exist->package_id !== $excludeId) {
            throw new ApiException('套餐名已存在，请更换');
        }
    }

    // menu_ids 规整为 int 数组（JSON 列读出可能是字符串/数组）
    private static function normalizeMenuIds($menuIds): array
    {
        if (is_string($menuIds)) {
            $menuIds = json_decode($menuIds, true) ?: [];
        }
        if (!is_array($menuIds)) {
            return [];
        }
        return array_values(array_map('intval', $menuIds));
    }

    // DB 行 -> JSON：列名 camelCase，menu_ids 解析为 int 数组，时间转 ISO-8601 UTC
    private static function mapRow(object $row): array
    {
        return [
            'packageId' => $row->package_id,
            'name' => $row->name,
            'status' => $row->status,
            'menuIds' => self::normalizeMenuIds($row->menu_ids),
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
