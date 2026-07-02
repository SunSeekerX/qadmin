<?php

namespace app\modules\system\social;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\ApiException;
use app\common\BusinessType;
use app\common\attributes\PublicRoute;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\OperLog;

// 社交登录控制器（薄壳）：校验 + 调 Service。属性镜像 NestJS @Public/@RequiresPermissions/@Log
// 本模块无 @DataScope、无 @RepeatSubmit；authorize-url/login 公开，bind/unbind/my-binds 仅需登录态
class SocialController
{
    // 获取授权跳转地址（公开）：透传 type/redirectUri/state，service 拼 OAuth2 授权 URL
    #[PublicRoute]
    public function authorizeUrl(Request $request): Response
    {
        $type = (string) $request->get('type', '');
        $redirectUri = (string) $request->get('redirectUri', '');
        $state = $request->get('state');
        return Result::data(SocialService::buildAuthorizeUrl($type, $redirectUri, is_string($state) ? $state : ''));
    }

    // 社交登录（公开）：未绑定返回 {data:{bound:false}}，已绑定发令牌 {token} 摊平在顶层
    #[PublicRoute]
    public function login(Request $request): Response
    {
        $dto = self::validateLoginBody($request);
        $userId = SocialService::resolveLoginUser($dto['type'], $dto['code'], $dto['redirectUri']);
        if (!$userId) {
            return Result::data(['bound' => false]);
        }
        $token = SocialService::issueTokenForSocial($userId, $request->getRealIp(), (string) ($request->header('user-agent') ?? ''));
        return Result::raw(['token' => $token]);
    }

    // 绑定第三方账号到当前用户（仅需登录态）
    #[OperLog(title: '社交账号绑定', businessType: BusinessType::GRANT)]
    public function bind(Request $request): Response
    {
        $dto = self::validateLoginBody($request);
        SocialService::bind($request->userId, $dto['type'], $dto['code'], $dto['redirectUri']);
        return Result::ok();
    }

    // 解绑第三方账号（仅需登录态）：删除当前用户该平台绑定，0 行也返回成功
    public function unbind(Request $request, $type): Response
    {
        SocialService::unbind($request->userId, (string) $type);
        return Result::ok();
    }

    // 我的社交绑定列表（仅需登录态）：仅返回绑定行，不 join social_user
    public function myBinds(Request $request): Response
    {
        return Result::data(SocialService::myBinds($request->userId));
    }

    // ========== 客户端配置 ==========

    // 分页查询客户端（list 与 detail 共用 query 权限）
    #[RequiresPermissions('system:social-client:query')]
    public function clientList(Request $request): Response
    {
        [$filter, $skip, $take] = self::parseListQuery($request);
        $result = SocialService::clientList($filter, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 客户端详情：不存在返回 data:null（不抛错）
    #[RequiresPermissions('system:social-client:query')]
    public function clientDetail(Request $request, $id): Response
    {
        return Result::data(SocialService::findClientById((int) $id));
    }

    // 新增客户端
    #[RequiresPermissions('system:social-client:add')]
    #[OperLog(title: '社交客户端', businessType: BusinessType::INSERT)]
    public function addClient(Request $request): Response
    {
        $dto = self::validateClientBody($request, false);
        SocialService::addClient($dto);
        return Result::ok();
    }

    // 编辑客户端：先校验存在性
    #[RequiresPermissions('system:social-client:edit')]
    #[OperLog(title: '社交客户端', businessType: BusinessType::UPDATE)]
    public function updateClient(Request $request): Response
    {
        $dto = self::validateClientBody($request, true);
        SocialService::updateClient($dto);
        return Result::ok();
    }

    // 删除客户端：逗号分隔 id，单条 SQL 删除，缺失 id 不报错
    #[RequiresPermissions('system:social-client:remove')]
    public function deleteClient(Request $request, $ids): Response
    {
        SocialService::deleteClient(explode(',', (string) $ids));
        return Result::ok();
    }

    // 校验 login/bind 请求体：type/code/redirectUri 必填字符串（@IsString 无 @IsOptional，空串亦合法）
    private static function validateLoginBody(Request $request): array
    {
        $type = $request->post('type');
        $code = $request->post('code');
        $redirectUri = $request->post('redirectUri');
        if (!is_string($type) || !is_string($code) || !is_string($redirectUri)) {
            throw new ApiException('参数校验失败', 400);
        }
        return ['type' => $type, 'code' => $code, 'redirectUri' => $redirectUri];
    }

    // 校验客户端新增/编辑请求体：whitelist 取已知列，type 必填字符串；其余可选字符串（缺省靠 DB 列默认）
    // isUpdate 时 id 必填数字。只回传 body 中出现的键，缺省键不写入（对齐 Object.assign(new SocialClient(), dto)）
    private static function validateClientBody(Request $request, bool $isUpdate): array
    {
        $type = $request->post('type');
        if (!is_string($type)) {
            throw new ApiException('参数校验失败', 400);
        }
        // camelCase 字段名 -> DB 列名；只收录出现且为字符串的键
        $fields = [
            'name' => 'name', 'type' => 'type', 'clientId' => 'client_id', 'clientSecret' => 'client_secret',
            'authorizeUrl' => 'authorize_url', 'tokenUrl' => 'token_url', 'userInfoUrl' => 'user_info_url',
            'scope' => 'scope', 'openidField' => 'openid_field', 'nicknameField' => 'nickname_field',
            'avatarField' => 'avatar_field', 'status' => 'status', 'remark' => 'remark',
        ];
        $dto = [];
        foreach ($fields as $key => $col) {
            $val = $request->post($key);
            if (is_string($val)) {
                $dto[$col] = $val;
            }
        }
        if ($isUpdate) {
            $id = $request->post('id');
            if (!is_numeric($id)) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto['id'] = (int) $id;
        }
        return $dto;
    }

    // 解析 list 过滤 + 分页：pageSize 缺省时 take=0（复刻 TypeORM LIMIT 0 quirk），name/status 仅 truthy 时过滤
    private static function parseListQuery(Request $request): array
    {
        $src = $request->get();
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
