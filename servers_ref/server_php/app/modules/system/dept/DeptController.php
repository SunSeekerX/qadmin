<?php

namespace app\modules\system\dept;

use support\Response;
use support\Redis;
use app\common\Request;
use app\common\Result;
use app\common\ApiException;
use app\common\RedisKeys;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\RepeatSubmit;
use app\common\attributes\OperLog;

// 部门管理控制器（薄壳）。属性镜像 NestJS 装饰器；treeselect 仅鉴权无权限
class DeptController
{
    // 新增部门
    #[RepeatSubmit]
    #[RequiresPermissions('system:dept:add')]
    #[OperLog(title: '部门管理', businessType: BusinessType::INSERT)]
    public function add(Request $request): Response
    {
        $dto = self::body($request);
        $userName = self::userName($request);
        $dto['createBy'] = $dto['updateBy'] = $userName;
        DeptService::addOrUpdate($dto);
        return Result::ok();
    }

    // 部门列表
    #[RequiresPermissions('system:dept:query')]
    public function list(Request $request): Response
    {
        $rows = DeptService::list($request->get('deptName'), $request->get('status'));
        return Result::data($rows);
    }

    // 部门树结构（无 @DataScope 装饰器，request->dataScope 不参与，传空）
    // 仅被用户新增/编辑表单(userDeptTreeSelect)调用，按 dept:query 或 user:add/edit 放行
    #[RequiresPermissions(['system:dept:query', 'system:user:add', 'system:user:edit'])]
    public function treeselect(Request $request): Response
    {
        return Result::data(DeptService::treeselectByOrg(null));
    }

    // 通过 id 查询部门
    #[RequiresPermissions('system:dept:query')]
    public function one(Request $request, $deptId): Response
    {
        return Result::data(DeptService::findRawById((int) $deptId));
    }

    // 查询除自己(含子类)外部门列表
    #[RequiresPermissions('system:dept:query')]
    public function outList(Request $request, $deptId): Response
    {
        return Result::data(DeptService::outList((int) $deptId));
    }

    // 修改部门
    #[RepeatSubmit]
    #[RequiresPermissions('system:dept:edit')]
    #[OperLog(title: '部门管理', businessType: BusinessType::UPDATE)]
    public function update(Request $request): Response
    {
        $dto = self::body($request);
        $dto['updateBy'] = self::userName($request);
        DeptService::addOrUpdate($dto);
        return Result::ok();
    }

    // 删除部门（存在子部门则拒绝）
    #[RequiresPermissions('system:dept:remove')]
    #[OperLog(title: '部门管理', businessType: BusinessType::DELETE)]
    public function delete(Request $request, $deptId): Response
    {
        $deptId = (int) $deptId;
        $childs = DeptService::findChildsByParentId($deptId);
        if ($childs) {
            throw new ApiException('该部门下还存在其他部门，无法删除');
        }
        DeptService::delete($deptId, self::userName($request));
        return Result::ok();
    }

    // 通过角色 id 查询该角色的数据权限。depts/checkedKeys 摊平到顶层（对齐 NestJS）
    // 仅被角色管理的数据权限对话框调用，按 role:query 或 dept:query 放行
    #[RequiresPermissions(['system:role:query', 'system:dept:query'])]
    public function roleDeptTreeselect(Request $request, $roleId): Response
    {
        $depts = DeptService::treeselect();
        $checkedKeys = DeptService::getCheckedKeys((int) $roleId);
        return Result::raw(['depts' => $depts, 'checkedKeys' => $checkedKeys]);
    }

    // 取请求体 JSON（对齐 NestJS @Body）
    // 校验对齐 NestJS 实体/AddDto：deptName/status @IsString，orderNum/parentId @IsNumber（必填）
    private static function body(Request $request): array
    {
        $body = json_decode($request->rawBody(), true);
        $body = is_array($body) ? $body : [];
        foreach (['deptName', 'status'] as $field) {
            if (!is_string($body[$field] ?? null)) {
                throw new ApiException("$field 必须是字符串", 400);
            }
        }
        foreach (['orderNum', 'parentId'] as $field) {
            if (!is_int($body[$field] ?? null) && !is_float($body[$field] ?? null)) {
                throw new ApiException("$field 必须是数字", 400);
            }
        }
        return $body;
    }

    // createBy/updateBy 用：从 Redis 取用户名（对齐 NestJS @User(userName, UserInfoPipe)）
    private static function userName(Request $request): string
    {
        return (string) (Redis::get(RedisKeys::adminName($request->userId)) ?? '');
    }
}
