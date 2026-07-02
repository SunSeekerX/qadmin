<?php

namespace app\modules\system\role;

use support\Response;
use PhpOffice\PhpSpreadsheet\Spreadsheet;
use PhpOffice\PhpSpreadsheet\Writer\Xlsx;
use app\common\Request;
use app\common\Result;
use app\common\Pagination;
use app\common\ApiException;
use app\common\BusinessType;
use app\common\attributes\OperLog;
use app\common\attributes\RepeatSubmit;
use app\common\attributes\RequiresPermissions;

// 角色管理控制器（薄壳）。对齐 NestJS RoleController
// dataScope/changeStatus/authUser cancel|cancelAll|selectAll 用 system:role:edit（对齐 NestJS）；无操作日志
class RoleController
{
    // 新增角色
    #[RepeatSubmit]
    #[RequiresPermissions('system:role:add')]
    #[OperLog(title: '角色管理', businessType: BusinessType::INSERT)]
    public function add(Request $request): Response
    {
        $body = self::body($request);
        self::validateSave($body);
        $userName = RoleService::resolveUserName((int) $request->userId);
        $body['createBy'] = $body['updateBy'] = $userName;
        RoleService::addOrUpdate($body);
        return Result::ok();
    }

    // 分页查询角色列表
    #[RequiresPermissions('system:role:query')]
    public function list(Request $request): Response
    {
        $page = Pagination::of($request);
        [$rows, $total] = RoleService::list(self::listFilters((array) $request->get()), $page->offset, $page->pageSize);
        return Result::page($rows, $total);
    }

    // 通过 id 查询单个角色（未找到返回 data:null，对齐 NestJS）
    #[RequiresPermissions('system:role:query')]
    public function one(Request $request, $roleId): Response
    {
        return Result::data(RoleService::detail((int) $roleId));
    }

    // 编辑角色
    #[RepeatSubmit]
    #[RequiresPermissions('system:role:edit')]
    #[OperLog(title: '角色管理', businessType: BusinessType::UPDATE)]
    public function update(Request $request): Response
    {
        $body = self::body($request);
        // 更新入口 roleId 必填且 > 0，否则拒绝（对齐 NestJS 更新 DTO @Min(1)）；防 roleId 缺失/=0 掉进新增分支误创建角色
        if (!isset($body['roleId']) || (int) $body['roleId'] < 1) {
            throw new ApiException('roleId 必须大于 0', 400);
        }
        self::validateSave($body);
        $body['updateBy'] = RoleService::resolveUserName((int) $request->userId);
        RoleService::addOrUpdate($body);
        return Result::ok();
    }

    // 分配数据权限（返回保存后的角色对象，对齐 NestJS）
    #[RepeatSubmit]
    #[RequiresPermissions('system:role:edit')]
    public function dataScope(Request $request): Response
    {
        $body = self::body($request);
        $body['updateBy'] = RoleService::resolveUserName((int) $request->userId);
        return Result::data(RoleService::updateDataScope($body));
    }

    // 删除角色（无 RepeatSubmit）
    #[RequiresPermissions('system:role:remove')]
    #[OperLog(title: '角色管理', businessType: BusinessType::DELETE)]
    public function delete(Request $request, $roleIds): Response
    {
        $userName = RoleService::resolveUserName((int) $request->userId);
        RoleService::delete(explode(',', (string) $roleIds), $userName);
        return Result::ok();
    }

    // 更改角色状态
    #[RepeatSubmit]
    #[RequiresPermissions('system:role:edit')]
    public function changeStatus(Request $request): Response
    {
        $body = self::body($request);
        $roleId = (int) ($body['roleId'] ?? 0);
        $status = (string) ($body['status'] ?? '');
        $userName = RoleService::resolveUserName((int) $request->userId);
        RoleService::changeStatus($roleId, $status, $userName);
        return Result::ok();
    }

    // 导出角色列表（过滤+分页同 list，在 body；导出当前页切片，对齐 NestJS；绕过统一封装走原始流）
    #[RepeatSubmit]
    #[RequiresPermissions('system:role:export')]
    #[OperLog(title: '角色管理', businessType: BusinessType::EXPORT, saveResponse: false)]
    public function export(Request $request): Response
    {
        $body = self::body($request);
        $pageNum = max(1, (int) ($body['pageNum'] ?? 1));
        $pageSize = (int) ($body['pageSize'] ?? 10);
        $offset = ($pageNum - 1) * $pageSize;
        [$rows] = RoleService::list(self::listFilters($body), $offset, $pageSize);
        return self::buildXlsx($rows);
    }

    // 分页获取角色下已分配的用户列表
    #[RequiresPermissions('system:role:query')]
    public function allocatedList(Request $request): Response
    {
        $page = Pagination::of($request);
        $roleId = (int) $request->get('roleId');
        [$rows, $total] = RoleService::allocatedList($roleId, self::authUserFilters((array) $request->get()), $page->offset, $page->pageSize, false);
        return Result::page($rows, $total);
    }

    // 分页获取角色下未分配的用户列表
    #[RequiresPermissions('system:role:query')]
    public function unallocatedList(Request $request): Response
    {
        $page = Pagination::of($request);
        $roleId = (int) $request->get('roleId');
        [$rows, $total] = RoleService::allocatedList($roleId, self::authUserFilters((array) $request->get()), $page->offset, $page->pageSize, true);
        return Result::page($rows, $total);
    }

    // 单个取消用户角色授权
    #[RepeatSubmit]
    #[RequiresPermissions('system:role:edit')]
    public function cancel(Request $request): Response
    {
        $body = self::body($request);
        $roleId = (int) ($body['roleId'] ?? 0);
        $userId = (int) ($body['userId'] ?? 0);
        RoleService::cancel($roleId, [$userId]);
        return Result::ok();
    }

    // 批量取消用户角色授权（query: roleId + userIds=1,2,3）
    #[RepeatSubmit]
    #[RequiresPermissions('system:role:edit')]
    public function cancelAll(Request $request): Response
    {
        $roleId = (int) $request->get('roleId');
        $userIds = explode(',', (string) $request->get('userIds', ''));
        RoleService::cancel($roleId, $userIds);
        return Result::ok();
    }

    // 给角色分配用户（query: roleId + userIds=1,2,3）
    #[RepeatSubmit]
    #[RequiresPermissions('system:role:edit')]
    public function selectAll(Request $request): Response
    {
        $roleId = (int) $request->get('roleId');
        $userIds = explode(',', (string) $request->get('userIds', ''));
        RoleService::selectAll($roleId, $userIds);
        return Result::ok();
    }

    // 列表过滤条件（含 params[beginTime]/params[endTime] 嵌套参数）。$src 为 query 或 body 数组
    private static function listFilters(array $src): array
    {
        $params = (array) ($src['params'] ?? []);
        return [
            'roleName' => (string) ($src['roleName'] ?? ''),
            'roleKey' => (string) ($src['roleKey'] ?? ''),
            'status' => (string) ($src['status'] ?? ''),
            'beginTime' => $params['beginTime'] ?? null,
            'endTime' => $params['endTime'] ?? null,
        ];
    }

    // authUser 列表过滤条件。$src 为 query 数组
    private static function authUserFilters(array $src): array
    {
        $params = (array) ($src['params'] ?? []);
        return [
            'userName' => (string) ($src['userName'] ?? ''),
            'phonenumber' => (string) ($src['phonenumber'] ?? ''),
            'status' => (string) ($src['status'] ?? ''),
            'beginTime' => $params['beginTime'] ?? null,
            'endTime' => $params['endTime'] ?? null,
        ];
    }

    // 取请求体 JSON（对齐 NestJS @Body；UI 发 application/json）
    private static function body(Request $request): array
    {
        $body = json_decode($request->rawBody(), true);
        return is_array($body) ? $body : [];
    }

    // 新增/编辑角色校验，对齐 NestJS 实体+AddDto：
    // roleName/roleKey/status @IsString，roleSort @IsNumber，menuCheckStrictly/deptCheckStrictly @IsBoolean，menuIds @IsArray（必填）
    private static function validateSave(array $body): void
    {
        foreach (['roleName', 'roleKey', 'status'] as $field) {
            if (!is_string($body[$field] ?? null)) {
                throw new ApiException("$field 必须是字符串", 400);
            }
        }
        // roleKey 非空，否则拒绝（对齐 NestJS 实体 @IsNotEmpty）；防空串绕过唯一去重短路
        if (($body['roleKey'] ?? '') === '') {
            throw new ApiException('roleKey 不能为空', 400);
        }
        // 字段最大长度，对齐 NestJS @MaxLength(30)
        if (mb_strlen((string) $body['roleName']) > 30) {
            throw new ApiException('roleName 长度不能超过 30', 400);
        }
        if (!is_int($body['roleSort'] ?? null) && !is_float($body['roleSort'] ?? null)) {
            throw new ApiException('roleSort 必须是数字', 400);
        }
        foreach (['menuCheckStrictly', 'deptCheckStrictly'] as $field) {
            if (!is_bool($body[$field] ?? null)) {
                throw new ApiException("$field 必须是布尔值", 400);
            }
        }
        if (!is_array($body['menuIds'] ?? null)) {
            throw new ApiException('menuIds 必须是数组', 400);
        }
    }

    // 列定义：[字段, 标签]，列序对齐 NestJS @Excel sort（roleId/.../status，再 createTime/createBy/remark）
    private const EXPORT_COLUMNS = [
        ['roleId', '角色ID'],
        ['roleName', '角色名称'],
        ['roleKey', '角色权限字符串'],
        ['roleSort', '显示顺序'],
        ['status', '角色状态'],
        ['createTime', '创建时间'],
        ['createBy', '创建人'],
        ['remark', '备注'],
    ];

    // 生成 XLSX 原始流（@Keep -> 无 code/msg 包裹；status 走 sys_normal_disable 字典映射）
    private static function buildXlsx(array $rows): Response
    {
        $book = new Spreadsheet();
        $sheet = $book->getActiveSheet();
        $col = 1;
        foreach (self::EXPORT_COLUMNS as [$field, $label]) {
            $sheet->setCellValue([$col++, 1], $label);
        }
        $rowIdx = 2;
        foreach ($rows as $row) {
            $col = 1;
            foreach (self::EXPORT_COLUMNS as [$field, $label]) {
                $value = $row[$field] ?? '';
                if ($field === 'status') {
                    $value = RoleService::statusLabel((string) $value);
                }
                $sheet->setCellValue([$col++, $rowIdx], (string) $value);
            }
            $rowIdx++;
        }
        $tmp = tempnam(sys_get_temp_dir(), 'role_xlsx_');
        (new Xlsx($book))->save($tmp);
        $body = file_get_contents($tmp);
        unlink($tmp);
        return new Response(200, [
            'Content-Type' => 'application/vnd.openxmlformats-officedocument.spreadsheetml.sheet',
            'Content-Disposition' => 'attachment; filename="role.xlsx"',
        ], $body);
    }
}
