<?php

namespace app\modules\system\user;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\ApiException;
use app\common\BusinessType;
use app\common\UploadSecurity;
use app\common\attributes\DataScope;
use app\common\attributes\OperLog;
use app\common\attributes\RepeatSubmit;
use app\common\attributes\RequiresPermissions;
use app\modules\system\tenant\TenantContext;

// 用户管理控制器（薄壳）。每个 action 注解镜像 NestJS 装饰器，权限/数据权限/日志以 NestJS 为准
// authRole/updateAuthRole/changeStatus 用 system:user:edit（对齐 NestJS）；getPostAndRole 用 add|edit、importTemplate 用 system:user:import（对齐 NestJS）
class UserController
{
    // 分页查询用户列表（数据范围作用于目标用户）
    #[DataScope(userAlias: 'user')]
    #[RequiresPermissions('system:user:query')]
    public function list(Request $request): Response
    {
        $dto = self::listQuery($request);
        $result = UserService::list($dto, $request->dataScope);
        return Result::page($result['rows'], $result['total']);
    }

    // 新增用户取选项：全部岗位 + 全部角色（对齐 NestJS 权限位 add|edit）
    #[RequiresPermissions(['system:user:add', 'system:user:edit'])]
    public function getPostAndRole(Request $request): Response
    {
        return Result::data([
            'posts' => UserService::listAllPosts(),
            'roles' => UserService::listAllRoles(),
        ]);
    }

    // 获取个人信息
    public function profile(Request $request): Response
    {
        $data = TenantContext::runIgnore(fn () => UserService::userAllInfo((int) $request->userId));
        $postGroup = $data ? implode('、', array_column($data['posts'], 'postName')) : '';
        $roleGroup = $data ? implode('、', array_column($data['roles'], 'roleName')) : '';
        return Result::data([
            'user' => $data,
            'postGroup' => $postGroup,
            'roleGroup' => $roleGroup,
        ]);
    }

    // 更改个人用户信息
    #[RepeatSubmit]
    #[OperLog(title: '用户管理', businessType: BusinessType::UPDATE)]
    public function updataProfile(Request $request): Response
    {
        $body = (array) $request->post();
        UserService::updataProfile($body, (int) $request->userId);
        return Result::ok();
    }

    // 更改个人密码（PUT body，对齐 NestJS）
    #[RepeatSubmit]
    #[OperLog(title: '用户管理', businessType: BusinessType::UPDATE, saveRequest: false)]
    public function updateSelfPwd(Request $request): Response
    {
        $oldPassword = (string) $request->post('oldPassword', '');
        $newPassword = (string) $request->post('newPassword', '');
        if ($oldPassword === '' || $newPassword === '') {
            throw new ApiException('参数错误');
        }
        UserService::updateSelfPwd($oldPassword, $newPassword, (int) $request->userId);
        return Result::ok();
    }

    // 上传头像（multipart avatarfile）：服务端 UUID 落盘，丢弃客户端文件名（对齐 NestJS saveLocalUpload）
    #[RepeatSubmit]
    public function avatar(Request $request): Response
    {
        $file = $request->file('avatarfile');
        if (!$file || !$file->isValid()) {
            throw new ApiException('文件格式错误');
        }
        $url = UploadSecurity::saveLocalUpload($file);
        UserService::updataProfile(['avatar' => $url], (int) $request->userId);
        return Result::data(['imgUrl' => $url]);
    }

    // 个人分页偏好（挡位配置 + 各位置选择），登录即可访问；须在 :userId 通配路由之前注册
    public function paginationPref(Request $request): Response
    {
        return Result::raw([
            'pageSizes' => UserService::getPageSizes(),
            'pagination' => UserService::getPagination((int) $request->userId),
        ]);
    }

    // 保存个人某位置选择的 pageSize
    public function updatePaginationPref(Request $request): Response
    {
        $key = (string) $request->post('key', '');
        $size = (int) $request->post('size', 0);
        if ($key === '' || strlen($key) > 100 || $size < 1 || $size > 1000) {
            throw new ApiException('参数错误');
        }
        UserService::setPagination((int) $request->userId, $key, $size);
        return Result::ok();
    }

    // 查询用户被分配的角色和角色列表
    #[RequiresPermissions('system:user:edit')]
    public function authRole(Request $request, $userId): Response
    {
        return Result::data(UserService::authRole((int) $userId));
    }

    // 给用户分配角色（query 参数，roleIds 为逗号分隔串）
    #[RepeatSubmit]
    #[RequiresPermissions('system:user:edit')]
    public function updateAuthRole(Request $request): Response
    {
        $userId = (int) $request->get('userId', 0);
        $roleIdsStr = (string) $request->get('roleIds', '');
        $roleIdArr = $roleIdsStr === '' ? [] : array_map('intval', explode(',', $roleIdsStr));
        $userName = UserService::resolveOperName((int) $request->userId);
        UserService::updateAuthRole($userId, $roleIdArr, $userName);
        return Result::ok();
    }

    // 改变用户状态（body）（NestJS 无日志）
    #[RepeatSubmit]
    #[RequiresPermissions('system:user:edit')]
    public function changeStatus(Request $request): Response
    {
        $userId = (int) $request->post('userId', 0);
        $status = (string) $request->post('status', '');
        $userName = UserService::resolveOperName((int) $request->userId);
        UserService::changeStatus($userId, $status, $userName);
        return Result::ok();
    }

    // 导出用户，@Keep 流；不入响应日志
    #[RepeatSubmit]
    #[DataScope(userAlias: 'user')]
    #[RequiresPermissions('system:user:export')]
    #[OperLog(title: '用户管理', businessType: BusinessType::EXPORT, saveResponse: false)]
    public function export(Request $request): Response
    {
        $dto = self::listQuery($request, true);
        $result = UserService::list($dto, $request->dataScope);
        return UserExcel::export($result['rows']);
    }

    // 下载导入模板（对齐 NestJS 权限位 system:user:import），@Keep 流
    #[RepeatSubmit]
    #[RequiresPermissions('system:user:import')]
    public function importTemplate(Request $request): Response
    {
        return UserExcel::template();
    }

    // 用户导入（multipart file）
    #[RepeatSubmit]
    #[RequiresPermissions('system:user:import')]
    public function importData(Request $request): Response
    {
        $file = $request->file('file');
        if (!$file || !$file->isValid()) {
            throw new ApiException('文件格式错误');
        }
        $data = UserExcel::parse($file->getRealPath());
        $userName = UserService::resolveOperName((int) $request->userId);
        UserService::insert($data, $userName);
        return Result::ok();
    }

    // 通过 id 查询用户信息（须在前面的 profile/pref/authRole 之后注册）
    #[DataScope(userAlias: 'user')]
    #[RequiresPermissions('system:user:query')]
    public function one(Request $request, $userId): Response
    {
        $posts = UserService::listAllPosts();
        $roles = UserService::listAllRoles();
        $user = UserService::userAllInfo((int) $userId, $request->dataScope);
        if ($user) {
            $user['deptId'] = $user['dept'] ? $user['dept']['deptId'] : null;
            $postIds = array_column($user['posts'], 'postId');
            $roleIds = array_column($user['roles'], 'roleId');
        } else {
            $postIds = [];
            $roleIds = [];
        }
        return Result::data([
            'user' => $user,
            'postIds' => $postIds,
            'roleIds' => $roleIds,
            'posts' => $posts,
            'roles' => $roles,
        ]);
    }

    // 新增用户
    #[RepeatSubmit]
    #[RequiresPermissions('system:user:add')]
    #[OperLog(title: '用户管理', businessType: BusinessType::INSERT)]
    public function add(Request $request): Response
    {
        $body = (array) $request->post();
        self::validateAdd($body);
        if (UserService::findOneByUserNameState($body['userName'])) {
            throw new ApiException('该用户名已存在，请更换');
        }
        $userName = UserService::resolveOperName((int) $request->userId);
        $body['createBy'] = $body['updateBy'] = $userName;
        UserService::addUser($body);
        return Result::ok();
    }

    // 编辑用户
    #[RepeatSubmit]
    #[RequiresPermissions('system:user:edit')]
    #[OperLog(title: '用户管理', businessType: BusinessType::UPDATE)]
    public function update(Request $request): Response
    {
        $body = (array) $request->post();
        if (empty($body['userName'])) {
            throw new ApiException('参数错误');
        }
        // NestJS 怪癖：以 userName 命中既有行为前提，否则报「该用户不存在」
        if (!UserService::findOneByUserNameState($body['userName'])) {
            throw new ApiException('该用户不存在');
        }
        $body['updateBy'] = UserService::resolveOperName((int) $request->userId);
        UserService::updateUser($body);
        return Result::ok();
    }

    // 删除用户（csv ids，软删）
    #[RequiresPermissions('system:user:remove')]
    #[OperLog(title: '用户管理', businessType: BusinessType::DELETE)]
    public function delete(Request $request, $userIds): Response
    {
        $userIdArr = explode(',', (string) $userIds);
        $userName = UserService::resolveOperName((int) $request->userId);
        UserService::delete($userIdArr, $userName);
        return Result::ok();
    }

    // 重置密码（body）
    #[RepeatSubmit]
    #[RequiresPermissions('system:user:resetPwd')]
    public function resetPwd(Request $request): Response
    {
        $userId = (int) $request->post('userId', 0);
        $password = (string) $request->post('password', '');
        if ($userId <= 0 || $password === '') {
            throw new ApiException('参数错误');
        }
        $userName = UserService::resolveOperName((int) $request->userId);
        UserService::resetPwd($userId, $password, $userName);
        return Result::ok();
    }

    // 新增用户校验，对齐 NestJS 实体+AddDto：
    // userName/nickName/password/status @IsString，postIds/roleIds @IsArray（必填）；deptId 可选 @IsNumber
    private static function validateAdd(array $body): void
    {
        foreach (['userName', 'nickName', 'password', 'status'] as $field) {
            if (!is_string($body[$field] ?? null)) {
                throw new ApiException("$field 必须是字符串", 400);
            }
        }
        foreach (['postIds', 'roleIds'] as $field) {
            if (!is_array($body[$field] ?? null)) {
                throw new ApiException("$field 必须是数组", 400);
            }
        }
        if (array_key_exists('deptId', $body) && $body['deptId'] !== null
            && !is_int($body['deptId']) && !is_float($body['deptId'])) {
            throw new ApiException('deptId 必须是数字', 400);
        }
    }

    // 提取列表查询条件（list 走 query，export 走 body）
    private static function listQuery(Request $request, bool $fromBody = false): array
    {
        $get = fn ($k) => $fromBody ? $request->post($k) : $request->get($k);
        $dto = [];
        if (($v = $get('userName')) !== null && $v !== '') {
            $dto['userName'] = (string) $v;
        }
        if (($v = $get('phonenumber')) !== null && $v !== '') {
            $dto['phonenumber'] = (string) $v;
        }
        if (($v = $get('status')) !== null && $v !== '') {
            $dto['status'] = (string) $v;
        }
        if (($v = $get('deptId')) !== null && $v !== '') {
            $dto['deptId'] = (int) $v;
        }
        if (($v = $get('params')) !== null && is_array($v)) {
            $dto['params'] = $v;
        }
        if (($v = $get('pageNum')) !== null && $v !== '') {
            $dto['pageNum'] = (int) $v;
        }
        if (($v = $get('pageSize')) !== null && $v !== '') {
            $dto['pageSize'] = (int) $v;
        }
        return $dto;
    }
}
