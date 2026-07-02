<?php

namespace app\modules\monitor\resource;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\attributes\RequiresPermissions;

// 资源监控控制器（薄壳）。对齐 Go MonitorHandler 的 resource 部分
// 全部读端，权限统一 monitor:resource:list。Go Ok(data) -> Result::data（null/数组均原样）
class ResourceController
{
    // GET /monitor/resource/table-sizes：表大小（最新快照或实时回退）
    #[RequiresPermissions('monitor:resource:list')]
    public function tableSizes(Request $request): Response
    {
        return Result::data(ResourceService::getLatestTableSizes());
    }

    // GET /monitor/resource/table-sizes/trend：表大小趋势（query: tableName, days 默认 7）
    #[RequiresPermissions('monitor:resource:list')]
    public function tableSizesTrend(Request $request): Response
    {
        $tableName = (string) $request->get('tableName', '');
        $days = (int) $request->get('days', 7);
        return Result::data(ResourceService::getTableSizeTrend($tableName, $days));
    }

    // GET /monitor/resource/redis-memory：最新 redis 内存快照（无则 null）
    #[RequiresPermissions('monitor:resource:list')]
    public function redisMemory(Request $request): Response
    {
        return Result::data(ResourceService::getLatestRedisMemory());
    }

    // GET /monitor/resource/redis-memory/history：内存快照历史概要（query: limit 默认 24）
    #[RequiresPermissions('monitor:resource:list')]
    public function redisMemoryHistory(Request $request): Response
    {
        $limit = (int) $request->get('limit', 24);
        return Result::data(ResourceService::getRedisMemoryHistory($limit));
    }
}
