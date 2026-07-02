<?php

namespace app\modules\monitor\diagnostics;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\attributes\PublicRoute;

// AI 诊断公开通道控制器（持 diag key 免登录访问；对齐 NestJS MonDiagController / server_py mon_diag_router）
// Key 走请求头 X-Diag-Key（不进 URL 避免泄露到历史/代理日志）；公开通道默认关(env)，未开时全部 404，开但 key 无效 401
// 公开通道只采本进程（无 worker 路由），故 cpu-profile 直接调 service 不走总线
class DiagController
{
    // GET /monitor/diag/index — 自描述入口：列出全部诊断端点
    #[PublicRoute]
    public function index(Request $request): Response
    {
        DiagnosticsService::assertDiagKey(self::diagKey($request));
        return Result::data([
            'service' => 'qadmin 系统性能诊断接口（PHP-Workerman worker 进程内视角）',
            'usage' => '所有端点都在请求头带 X-Diag-Key:<诊断Key>。endpoints[].path 是相对本入口(index) URL 的同级端点名，'
                . '把入口 URL 末段 index 替换成该 path 即为完整地址。多 worker 部署下请求随机落在某个 worker，响应中的 workerId 标识来源',
            'endpoints' => [
                ['path' => 'report', 'desc' => '综合诊断报告(JSON)：实时 CPU%/事件循环延迟、进程指标、Redis 慢查询。排查问题先看这个'],
                ['path' => 'cpu-profile?seconds=10&top=30', 'desc' => 'CPU 采样：本端 PHP-Workerman 同步 worker 不支持请求级采样（返回空 hot + 说明）；可用管理端总线采样其他后端'],
                ['path' => 'realtime', 'desc' => '1 秒窗口实测：真实 CPU%、事件循环延迟(ms)、内存'],
            ],
        ]);
    }

    // GET /monitor/diag/report — AI 综合诊断报告
    #[PublicRoute]
    public function report(Request $request): Response
    {
        DiagnosticsService::assertDiagKey(self::diagKey($request));
        return Result::data(DiagnosticsService::getAiReport());
    }

    // GET /monitor/diag/cpu-profile — CPU 采样（仅本进程，本端结构化降级）
    #[PublicRoute]
    public function cpuProfile(Request $request): Response
    {
        DiagnosticsService::assertDiagKey(self::diagKey($request));
        $sec = min(60, max(1, self::parseInt($request->get('seconds'), 10)));
        $topN = min(200, max(1, self::parseInt($request->get('top'), 30)));
        return Result::data(DiagnosticsService::runCpuProfile($sec, $topN, $request->get('format') === 'raw'));
    }

    // GET /monitor/diag/realtime — 实时运行指标
    #[PublicRoute]
    public function realtime(Request $request): Response
    {
        DiagnosticsService::assertDiagKey(self::diagKey($request));
        return Result::data(DiagnosticsService::getRealtimeStats());
    }

    // 取 X-Diag-Key 请求头（缺失返回 null）
    private static function diagKey(Request $request): ?string
    {
        $key = $request->header('x-diag-key');
        return $key !== null && $key !== '' ? (string) $key : null;
    }

    private static function parseInt($value, int $default): int
    {
        return is_numeric($value) ? (int) $value : $default;
    }
}
