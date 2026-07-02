<?php

namespace app\modules\monitor\diagnostics;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\attributes\RequiresPermissions;
use app\common\attributes\RequiresRoles;

// 性能诊断管理端控制器（薄壳）。JWT + 权限 monitor:diagnostics:list；密钥端点额外锁超管(admin)
// 对齐 NestJS MonDiagnosticsController / server_py mon_diagnostics_router：
// cpu-profile(可指定 worker 经总线采样) / workers / realtime / report / diag-key(读·重置)
// AI 走 /monitor/diag/*（独立 diag key 认证），两套通道并存互不影响
class DiagnosticsController
{
    // GET /monitor/diagnostics/cpu-profile — CPU 采样（seconds 1-60, top 1-200, format=raw, worker 指定目标进程）
    #[RequiresPermissions('monitor:diagnostics:list')]
    #[RequiresRoles('admin')]
    public function cpuProfile(Request $request): Response
    {
        $sec = min(60, max(1, self::parseInt($request->get('seconds'), 10)));
        $topN = min(200, max(1, self::parseInt($request->get('top'), 30)));
        $worker = $request->get('worker');
        $worker = ($worker !== null && $worker !== '') ? (string) $worker : null;
        return Result::data(DiagProfileBus::dispatch($worker, $sec, $topN, $request->get('format') === 'raw'));
    }

    // GET /monitor/diagnostics/workers — 在线 worker 列表（供采样选择目标进程）
    #[RequiresPermissions('monitor:diagnostics:list')]
    #[RequiresRoles('admin')]
    public function workers(Request $request): Response
    {
        return Result::data(DiagProfileBus::listWorkers());
    }

    // GET /monitor/diagnostics/realtime — 实时运行指标（1 秒窗口实测）
    #[RequiresPermissions('monitor:diagnostics:list')]
    #[RequiresRoles('admin')]
    public function realtime(Request $request): Response
    {
        return Result::data(DiagnosticsService::getRealtimeStats());
    }

    // GET /monitor/diagnostics/report — AI 综合诊断报告（与 /monitor/diag/report 同款）
    #[RequiresPermissions('monitor:diagnostics:list')]
    #[RequiresRoles('admin')]
    public function report(Request $request): Response
    {
        return Result::data(DiagnosticsService::getAiReport());
    }

    // GET /monitor/diagnostics/diag-key — 获取 AI 诊断 Key（密钥敏感，锁超管）
    #[RequiresPermissions('monitor:diagnostics:list')]
    #[RequiresRoles('admin')]
    public function getDiagKey(Request $request): Response
    {
        return Result::data(['key' => DiagnosticsService::getDiagKey()]);
    }

    // POST /monitor/diagnostics/diag-key/regenerate — 生成/重置 AI 诊断 Key（密钥敏感，锁超管）
    #[RequiresPermissions('monitor:diagnostics:list')]
    #[RequiresRoles('admin')]
    public function regenerateDiagKey(Request $request): Response
    {
        return Result::data(['key' => DiagnosticsService::regenerateDiagKey()]);
    }

    // 解析查询参数为 int，非法/缺失回退默认（外部输入边界，对齐 NestJS parseInt(x)||default）
    private static function parseInt($value, int $default): int
    {
        return is_numeric($value) ? (int) $value : $default;
    }
}
