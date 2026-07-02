<?php

namespace app\modules\monitor\log;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\BusinessType;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\OperLog;

// 监控-日志控制器（薄壳）。鉴权/权限/操作日志由全局中间件按 attributes 处理
// 对齐 NestJS LogController：operlog 标题 '日志管理'，logininfor 标题 '日志记录'
class LogController
{
    // ========== 操作日志 oper_log ==========

    // 分页查询操作日志
    #[RequiresPermissions('monitor:operlog:query')]
    public function operLogList(Request $request): Response
    {
        $result = LogService::operLogList(self::operFilter($request, false), self::page($request, false));
        return Result::page($result['rows'], $result['total']);
    }

    // 清空操作日志（字面路由先于 :operLogIds 注册）
    #[RequiresPermissions('monitor:operlog:remove')]
    #[OperLog(title: '日志管理', businessType: BusinessType::CLEAN)]
    public function cleanOperLog(Request $request): Response
    {
        LogService::cleanOperLog();
        return Result::ok();
    }

    // 删除操作日志（逗号分隔 id）
    #[RequiresPermissions('monitor:operlog:remove')]
    #[OperLog(title: '日志管理', businessType: BusinessType::DELETE)]
    public function deleteOperLog(Request $request, string $operLogIds): Response
    {
        LogService::deleteOperLog(explode(',', $operLogIds));
        return Result::ok();
    }

    // 导出操作日志（@Keep -> 原始 xlsx 流；isSaveResponseData=false）
    #[RequiresPermissions('monitor:operlog:export')]
    #[OperLog(title: '日志管理', businessType: BusinessType::EXPORT, saveResponse: false)]
    public function exportOperlog(Request $request): Response
    {
        $result = LogService::operLogList(self::operFilter($request, true), self::page($request, true));
        return LogExcel::exportOper($result['rows']);
    }

    // ========== 登录日志 logininfor ==========

    // 分页查询登录日志
    #[RequiresPermissions('monitor:logininfor:query')]
    public function logininforList(Request $request): Response
    {
        $result = LogService::logininforList(self::logininforFilter($request, false), self::page($request, false));
        return Result::page($result['rows'], $result['total']);
    }

    // 清空登录日志（字面路由先于 :logininforIds 注册）
    #[RequiresPermissions('monitor:logininfor:remove')]
    #[OperLog(title: '日志记录', businessType: BusinessType::CLEAN)]
    public function cleanLogininfor(Request $request): Response
    {
        LogService::cleanLogininfor();
        return Result::ok();
    }

    // 账户解锁（NestJS 缺此路由，Go 实现为 no-op；admin:login_attempts 按 IP 键，用户名无法清，返回成功对齐前端按钮）
    #[RequiresPermissions('monitor:logininfor:unlock')]
    public function unlock(Request $request, string $userName): Response
    {
        return Result::ok('解锁成功');
    }

    // 删除登录日志（逗号分隔 id）
    #[RequiresPermissions('monitor:logininfor:remove')]
    #[OperLog(title: '日志记录', businessType: BusinessType::DELETE)]
    public function deleteLogininfor(Request $request, string $logininforIds): Response
    {
        LogService::deleteLogininfor(explode(',', $logininforIds));
        return Result::ok();
    }

    // 导出登录日志（@Keep -> 原始 xlsx 流；isSaveResponseData=false）
    #[RequiresPermissions('monitor:logininfor:export')]
    #[OperLog(title: '日志记录', businessType: BusinessType::EXPORT, saveResponse: false)]
    public function exportLogininfor(Request $request): Response
    {
        $result = LogService::logininforList(self::logininforFilter($request, true), self::page($request, true));
        return LogExcel::exportLogininfor($result['rows']);
    }

    // 分页/排序参数：列表取 query，导出取 body（对齐 NestJS PaginationPipe + @Body）
    // take = pageSize ?? 0；take=0 表示不限行（service 内不加 limit），对齐 TypeORM take(0)
    private static function page(Request $request, bool $body): array
    {
        $get = $body ? fn($k) => $request->post($k) : fn($k) => $request->get($k);
        $pageNum = (int) ($get('pageNum') ?: 0);
        $pageSize = (int) ($get('pageSize') ?: 0);
        return [
            'offset' => $pageNum ? ($pageNum - 1) * $pageSize : 0,
            'limit' => $pageSize,
            'orderByColumn' => $get('orderByColumn') ?: null,
            'isAsc' => $get('isAsc') ?: null,
        ];
    }

    // 操作日志过滤：列表取 query，导出取 body
    private static function operFilter(Request $request, bool $body): array
    {
        $get = $body ? fn($k) => $request->post($k) : fn($k) => $request->get($k);
        return [
            'title' => $get('title'),
            'operName' => $get('operName'),
            'businessType' => $get('businessType'),
            'status' => $get('status'),
            'params' => $get('params'),
        ];
    }

    // 登录日志过滤：列表取 query，导出取 body
    private static function logininforFilter(Request $request, bool $body): array
    {
        $get = $body ? fn($k) => $request->post($k) : fn($k) => $request->get($k);
        return [
            'ipaddr' => $get('ipaddr'),
            'userName' => $get('userName'),
            'status' => $get('status'),
            'params' => $get('params'),
        ];
    }
}
