<?php

namespace app\modules\system\tenant;

use support\Redis;
use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\RedisKeys;
use app\common\ApiException;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\OperLog;

// 租户套餐管理控制器（薄壳）。整类等价 NestJS @TenantIgnore + @UseGuards(PlatformAdminGuard)
// 全部接口需 JWT（中间件）+ platformAdmin()（tenantId===0）；enabled-list 无 @RequiresPermissions
// 权限串复用 system:tenant:*（无 system:tenant-package:*）
class TenantPackageController
{
    // 启用套餐列表（新增/编辑租户下拉用，无权限要求，仅需平台超管登录）
    public function enabledList(Request $request): Response
    {
        self::platformAdmin($request);
        return Result::data(TenantPackageService::listEnabled());
    }

    // 分页查询套餐
    #[RequiresPermissions('system:tenant:query')]
    public function list(Request $request): Response
    {
        self::platformAdmin($request);
        [$filter, $skip, $take] = self::parseListQuery($request->get());
        $result = TenantPackageService::list($filter, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 套餐详情；不存在返回 data:null
    #[RequiresPermissions('system:tenant:query')]
    public function one(Request $request, $id): Response
    {
        self::platformAdmin($request);
        return Result::data(TenantPackageService::findById((int) $id));
    }

    // 新增套餐
    #[RequiresPermissions('system:tenant:add')]
    #[OperLog(title: '租户套餐', businessType: BusinessType::INSERT)]
    public function add(Request $request): Response
    {
        self::platformAdmin($request);
        TenantPackageService::addPackage(self::validateBody($request, false));
        return Result::ok();
    }

    // 编辑套餐：菜单变化时回调级联更新该套餐下所有租户角色权限
    #[RequiresPermissions('system:tenant:edit')]
    #[OperLog(title: '租户套餐', businessType: BusinessType::UPDATE)]
    public function update(Request $request): Response
    {
        self::platformAdmin($request);
        $dto = self::validateBody($request, true);
        TenantPackageService::updatePackage($dto, fn ($packageId, $menuIds) => TenantService::onPackageMenuChange($packageId, $menuIds));
        return Result::ok();
    }

    // 删除套餐：逗号分隔 id，删除前校验无租户在用
    #[RequiresPermissions('system:tenant:remove')]
    #[OperLog(title: '租户套餐', businessType: BusinessType::DELETE)]
    public function delete(Request $request, $ids): Response
    {
        self::platformAdmin($request);
        TenantPackageService::delete(explode(',', (string) $ids), self::currentUserName($request), fn ($packageId) => TenantService::countByPackageId($packageId));
        return Result::ok();
    }

    // 平台超管校验（等价 NestJS PlatformAdminGuard，仅 tenantId=0 可操作）
    private static function platformAdmin(Request $request): void
    {
        if ($request->tenantId !== 0) {
            throw new ApiException('仅平台超级管理员可操作', 403);
        }
    }

    // 从 Redis 取当前用户名（对齐 NestJS UserInfoPipe）
    private static function currentUserName(Request $request): string
    {
        $name = Redis::get(RedisKeys::adminName($request->userId));
        return ($name === null || $name === false) ? '' : (string) $name;
    }

    // 校验请求体：name 必填，menuIds 必须为数组；isUpdate 时 packageId 必填
    private static function validateBody(Request $request, bool $isUpdate): array
    {
        $name = $request->post('name');
        $menuIds = $request->post('menuIds');
        if (!is_string($name) || $name === '' || !is_array($menuIds)) {
            throw new ApiException('参数校验失败', 400);
        }
        $dto = [
            'name' => $name,
            'status' => is_string($request->post('status')) ? $request->post('status') : '0',
            'menuIds' => array_values(array_map('intval', $menuIds)),
            'remark' => is_string($request->post('remark')) ? $request->post('remark') : '',
        ];
        if ($isUpdate) {
            $packageId = $request->post('packageId');
            if (!is_numeric($packageId)) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto['packageId'] = (int) $packageId;
        }
        return $dto;
    }

    // 解析 list 过滤 + 分页：pageSize 缺省时 take=0（复刻 TypeORM LIMIT 0 quirk）
    private static function parseListQuery($src): array
    {
        $src = is_array($src) ? $src : [];
        $filter = [
            'name' => isset($src['name']) ? (string) $src['name'] : '',
            'status' => isset($src['status']) ? (string) $src['status'] : '',
        ];
        $pageNum = isset($src['pageNum']) && is_numeric($src['pageNum']) ? (int) $src['pageNum'] : 0;
        $pageSize = isset($src['pageSize']) && is_numeric($src['pageSize']) ? (int) $src['pageSize'] : 0;
        $skip = $pageNum ? ($pageNum - 1) * $pageSize : 0;
        $take = $pageSize;
        return [$filter, $skip, $take];
    }
}
