<?php

namespace app\modules\monitor\worker;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\attributes\RequiresPermissions;

// Worker 监控控制器（薄壳）。对齐 Go MonitorHandler 的 worker 段与 server_py mon_worker_router
// 三端点均 GET、权限 monitor:resource:list（OR）、无 @Log/@RepeatSubmit/@DataScope
// Go response.Ok(c,data) -> Result::data（{code,msg,data}）
class WorkerController
{
    // WorkerStream 在响应头前及每次发送重验 monitor:resource:list，撤权返回真实 403。
    public function stream(Request $request): Response
    {
        return WorkerStream::response($request);
    }

    // GET /monitor/worker/list：在线 worker 列表 [{id,lang,pid,hostname,startedAt,lastHeartbeat,isOnline}]
    #[RequiresPermissions('monitor:resource:list')]
    public function list(Request $request): Response
    {
        return Result::data(WorkerService::list());
    }

    // GET /monitor/worker/metrics：聚合指标 {workers,metrics,slots}
    #[RequiresPermissions('monitor:resource:list')]
    public function metrics(Request $request): Response
    {
        return Result::data(WorkerService::metrics());
    }

    // GET /monitor/worker/trends?workerId=：趋势数据（空/单 ID 返回对象，all 返回映射）
    #[RequiresPermissions('monitor:resource:list')]
    public function trends(Request $request): Response
    {
        // 原样取 query，无校验（对齐 spec §2：raw $request->get('workerId','')）
        return Result::data(WorkerService::trends((string) $request->get('workerId', '')));
    }
}
