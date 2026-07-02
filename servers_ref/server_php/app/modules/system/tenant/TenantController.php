<?php

namespace app\modules\system\tenant;

use support\Redis;
use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\RedisKeys;
use app\common\ApiException;
use app\common\BusinessType;
use app\common\attributes\PublicRoute;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\OperLog;

// 租户管理控制器（薄壳）。整类等价 NestJS @TenantIgnore + @UseGuards(PlatformAdminGuard)
// - 公开接口（simple-list/get-id-by-website/get-id-by-name/register）：#[PublicRoute]，跳过 JWT + 平台超管校验
// - 其余接口：JWT（中间件）+ platformAdmin()（tenantId===0）+ #[RequiresPermissions]
// @TenantIgnore 语义：本控制器查询的是全局非隔离表 sys_tenant，不叠加 tenant 过滤
class TenantController
{
    // 启用租户列表（登录前下拉，公开）
    #[PublicRoute]
    public function simpleList(Request $request): Response
    {
        return Result::data(TenantService::getSimpleList());
    }

    // 按域名取启用租户编号（登录页自动定位，公开）
    #[PublicRoute]
    public function getIdByWebsite(Request $request): Response
    {
        return Result::data(TenantService::getTenantIdByWebsite($request->get('website')));
    }

    // 按租户名取启用租户编号（公开）
    #[PublicRoute]
    public function getIdByName(Request $request): Response
    {
        return Result::data(TenantService::getTenantIdByName($request->get('name')));
    }

    // 租户自助注册（公开，图形验证码 + 限流防滥用）
    // 对齐 NestJS @Throttle{limit:5,ttl:60000}：按 IP 60s 内最多 5 次，超限抛 429
    #[PublicRoute]
    public function register(Request $request): Response
    {
        self::throttleRegister($request->getRealIp());
        TenantService::registerTenant([
            'uuid' => (string) $request->post('uuid', ''),
            'code' => (string) $request->post('code', ''),
            'name' => (string) $request->post('name', ''),
            'contactName' => $request->post('contactName'),
            'contactMobile' => $request->post('contactMobile'),
            'username' => (string) $request->post('username', ''),
            'password' => (string) $request->post('password', ''),
        ]);
        return Result::ok();
    }

    // 分页查询租户
    #[RequiresPermissions('system:tenant:query')]
    public function list(Request $request): Response
    {
        self::platformAdmin($request);
        [$filter, $skip, $take] = self::parseListQuery($request->get());
        $result = TenantService::list($filter, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 租户详情；不存在返回 data:null（不抛错）
    #[RequiresPermissions('system:tenant:query')]
    public function one(Request $request, $id): Response
    {
        self::platformAdmin($request);
        return Result::data(TenantService::findById((int) $id));
    }

    // 新增租户：createBy=当前 userName
    #[RequiresPermissions('system:tenant:add')]
    #[OperLog(title: '租户管理', businessType: BusinessType::INSERT)]
    public function add(Request $request): Response
    {
        self::platformAdmin($request);
        $dto = self::validateBody($request, false);
        TenantService::createTenant($dto, self::currentUserName($request));
        return Result::ok();
    }

    // 编辑租户：updateBy=当前 userName
    #[RequiresPermissions('system:tenant:edit')]
    #[OperLog(title: '租户管理', businessType: BusinessType::UPDATE)]
    public function update(Request $request): Response
    {
        self::platformAdmin($request);
        $dto = self::validateBody($request, true);
        TenantService::updateTenant($dto, self::currentUserName($request));
        return Result::ok();
    }

    // 删除租户：逗号分隔 id
    #[RequiresPermissions('system:tenant:remove')]
    #[OperLog(title: '租户管理', businessType: BusinessType::DELETE)]
    public function delete(Request $request, $ids): Response
    {
        self::platformAdmin($request);
        TenantService::deleteTenant(explode(',', (string) $ids), self::currentUserName($request));
        return Result::ok();
    }

    // 注册限流：按 IP，60s 窗口内最多 5 次（对齐 NestJS @Throttle{limit:5,ttl:60000}）
    // 本端无全局 throttler 子系统，仅此公开接口需要，故就近用 INCR+EXPIRE 实现
    // 注意：使用 RedisKeys 未注册的本地 key（注册表禁改），见 gotchas
    private static function throttleRegister(string $ip): void
    {
        $key = "tenant:register:throttle:$ip";
        $count = (int) Redis::incr($key);
        if ($count === 1) {
            Redis::expire($key, 60);
        }
        if ($count > 5) {
            throw new ApiException('ThrottlerException: Too Many Requests', 429);
        }
    }

    // 平台超管校验（等价 NestJS PlatformAdminGuard，仅 tenantId=0 可操作）
    private static function platformAdmin(Request $request): void
    {
        if ($request->tenantId !== 0) {
            throw new ApiException('仅平台超级管理员可操作', 403);
        }
    }

    // 从 Redis 取当前用户名（对齐 NestJS UserInfoPipe 读 admin:userName:token:{userId}）
    private static function currentUserName(Request $request): string
    {
        $name = Redis::get(RedisKeys::adminName($request->userId));
        return ($name === null || $name === false) ? '' : (string) $name;
    }

    // 校验请求体：whitelist 取所需字段，必填校验，数字字段转 number；isUpdate 时 tenantId 必填
    private static function validateBody(Request $request, bool $isUpdate): array
    {
        $name = $request->post('name');
        $packageId = $request->post('packageId');
        if (!is_string($name) || $name === '' || !is_numeric($packageId)) {
            throw new ApiException('参数校验失败', 400);
        }
        $dto = [
            'name' => $name,
            'contactName' => is_string($request->post('contactName')) ? $request->post('contactName') : '',
            'contactMobile' => is_string($request->post('contactMobile')) ? $request->post('contactMobile') : '',
            'website' => is_string($request->post('website')) ? $request->post('website') : '',
            'status' => is_string($request->post('status')) ? $request->post('status') : '0',
            'packageId' => (int) $packageId,
            'expireTime' => self::normalizeExpire($request->post('expireTime')),
            'accountCount' => is_numeric($request->post('accountCount')) ? (int) $request->post('accountCount') : 0,
            'remark' => is_string($request->post('remark')) ? $request->post('remark') : '',
        ];
        // username/password 仅新增时需要（编辑弹窗不显示这两项，updateTenant 也不使用它们）
        if (!$isUpdate) {
            $username = $request->post('username');
            $password = $request->post('password');
            if (!is_string($username) || $username === '' || !is_string($password) || $password === '') {
                throw new ApiException('参数校验失败', 400);
            }
            $dto['username'] = $username;
            $dto['password'] = $password;
        }
        if ($isUpdate) {
            $tenantId = $request->post('tenantId');
            if (!is_numeric($tenantId)) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto['tenantId'] = (int) $tenantId;
        }
        return $dto;
    }

    // expireTime 边界规整：空值落 null；前端当前提交 date-only(YYYY-MM-DD)，NestJS 直接原样落 datetime
    // 这里保持同合同：纯日期补 00:00:00；其余可解析值按其自身时区/UTC 归一化，避免引入业务时区换算漂移
    private static function normalizeExpire($value): ?string
    {
        if ($value === null || $value === '' || $value === false) {
            return null;
        }
        $s = trim((string) $value);
        if (preg_match('/^\d{4}-\d{2}-\d{2}$/', $s) === 1) {
            return $s . ' 00:00:00';
        }
        $ts = strtotime($s);
        return $ts === false ? null : gmdate('Y-m-d H:i:s', $ts);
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
