<?php

namespace app\modules\monitor\cache;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\attributes\RequiresPermissions;

// 缓存监控控制器（薄壳）。对齐 Go MonitorHandler 的 cache 部分
// query 用 monitor:cache:query，clear 用 monitor:cache:remove
// Go Ok(data)->Result::data；Go OkMsg("ok")->Result::ok('ok')；Go Fail(msg)->Service 抛 ApiException(HTTP200 code500)
class CacheController
{
    // GET /monitor/cache：redis 概览
    #[RequiresPermissions('monitor:cache:list')]
    public function overview(Request $request): Response
    {
        return Result::data(CacheService::overview());
    }

    // GET /monitor/cache/getNames：缓存名列表
    #[RequiresPermissions('monitor:cache:list')]
    public function getNames(Request $request): Response
    {
        return Result::data(CacheService::names());
    }

    // GET /monitor/cache/getKeys/{cacheName}：键列表
    #[RequiresPermissions('monitor:cache:list')]
    public function getKeys(Request $request, $cacheName): Response
    {
        return Result::data(CacheService::keys((string) $cacheName));
    }

    // GET /monitor/cache/getValue/{cacheName}/{cacheKey}：键值（cacheKey 通配，可含 :）
    #[RequiresPermissions('monitor:cache:list')]
    public function getValue(Request $request, $cacheName, $cacheKey): Response
    {
        return Result::data(CacheService::value((string) $cacheName, (string) $cacheKey));
    }

    // DELETE /monitor/cache/clearCacheName/{cacheName}：按名清理
    #[RequiresPermissions('monitor:cache:remove')]
    public function clearCacheName(Request $request, $cacheName): Response
    {
        CacheService::clearName((string) $cacheName);
        return Result::ok('ok');
    }

    // DELETE /monitor/cache/clearCacheKey/{cacheKey}：按 key 清理（通配尾段）
    #[RequiresPermissions('monitor:cache:remove')]
    public function clearCacheKey(Request $request, $cacheKey): Response
    {
        CacheService::clearKey((string) $cacheKey);
        return Result::ok('ok');
    }

    // DELETE /monitor/cache/clearCacheAll：清空整个 qadmin: 命名空间
    #[RequiresPermissions('monitor:cache:remove')]
    public function clearCacheAll(Request $request): Response
    {
        CacheService::clearAll();
        return Result::ok('ok');
    }
}
