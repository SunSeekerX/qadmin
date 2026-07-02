<?php

namespace app\modules\infra\api_log;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\OperLog;

// API 日志控制器（薄壳）：校验 + 调 Service。属性镜像 NestJS @RequiresPermissions/@Log
// 控制器基址 infra/api-log，路由见 routes.php
class ApiLogController
{
    // 分页查询访问日志
    #[RequiresPermissions('infra:api-access-log:query')]
    public function accessList(Request $request): Response
    {
        [$dto, $skip, $take] = self::parseAccessQuery($request);
        $result = ApiLogService::accessList($dto, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 分页查询错误日志
    #[RequiresPermissions('infra:api-error-log:query')]
    public function errorList(Request $request): Response
    {
        [$dto, $skip, $take] = self::parseErrorQuery($request);
        $result = ApiLogService::errorList($dto, $skip, $take);
        return Result::page($result['rows'], $result['total']);
    }

    // 更新错误日志处理状态：id 路由参数，status 走 query（前端 params:{status}）。返回 {code,msg}
    #[RequiresPermissions('infra:api-error-log:edit')]
    #[OperLog(title: 'API错误日志', businessType: BusinessType::UPDATE)]
    public function process(Request $request, $id): Response
    {
        // status 无白名单校验，按 NestJS 原样写入（faithful port）
        $status = (string) ($request->get('status') ?? '');
        ApiLogService::updateErrorProcess((int) $id, $status);
        return Result::ok();
    }

    // 清空访问日志（无参数）。返回 {code,msg}，删除条数不外露（对齐 NestJS 控制器丢弃 DeleteResult）
    #[RequiresPermissions('infra:api-access-log:remove')]
    #[OperLog(title: 'API访问日志', businessType: BusinessType::CLEAN)]
    public function clean(Request $request): Response
    {
        ApiLogService::cleanAccess();
        return Result::ok();
    }

    // 解析访问日志查询：requestUrl/userId/params 过滤 + 分页（pageSize 缺省 take=0 复刻 LIMIT 0）
    private static function parseAccessQuery(Request $request): array
    {
        $src = $request->get();
        $src = is_array($src) ? $src : [];
        $dto = [
            'requestUrl' => isset($src['requestUrl']) ? (string) $src['requestUrl'] : '',
            'userId' => isset($src['userId']) && is_numeric($src['userId']) ? (int) $src['userId'] : 0,
            // Workerman 原生解析 params[beginTime]=... 为嵌套数组
            'params' => isset($src['params']) && is_array($src['params']) ? $src['params'] : null,
        ];
        return [$dto, ...self::parsePage($src)];
    }

    // 解析错误日志查询：requestUrl/processStatus 过滤 + 分页
    private static function parseErrorQuery(Request $request): array
    {
        $src = $request->get();
        $src = is_array($src) ? $src : [];
        $dto = [
            'requestUrl' => isset($src['requestUrl']) ? (string) $src['requestUrl'] : '',
            'processStatus' => isset($src['processStatus']) ? (string) $src['processStatus'] : '',
        ];
        return [$dto, ...self::parsePage($src)];
    }

    // 分页 skip/take（复刻 PaginationPipe）：缺 pageSize 时 take=0 → LIMIT 0 → 空 rows
    private static function parsePage($src): array
    {
        $pageNum = isset($src['pageNum']) && is_numeric($src['pageNum']) ? (int) $src['pageNum'] : 0;
        $pageSize = isset($src['pageSize']) && is_numeric($src['pageSize']) ? (int) $src['pageSize'] : 0;
        $skip = $pageNum ? ($pageNum - 1) * $pageSize : 0;
        return [$skip, $pageSize];
    }
}
