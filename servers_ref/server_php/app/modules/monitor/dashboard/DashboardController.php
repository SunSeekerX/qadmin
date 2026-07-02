<?php

namespace app\modules\monitor\dashboard;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\attributes\RequiresPermissions;

// 仪表盘控制器（薄壳）。对齐 NestJS MonDashboardController
// GET /monitor/dashboard 单接口聚合，属敏感运维面，权限 monitor:dashboard:query（前端首页按同权限优雅降级）
class DashboardController
{
    // GET /monitor/dashboard：仪表盘全量数据
    #[RequiresPermissions('monitor:dashboard:query')]
    public function getAll(Request $request): Response
    {
        return Result::data(DashboardService::getAll());
    }
}
