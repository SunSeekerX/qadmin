package com.qadmin.modules.monitor.cache

import com.qadmin.common.DataObj
import com.qadmin.common.RequiresPermissions
import com.qadmin.modules.monitor.server.MonitorService
import org.springframework.web.bind.annotation.DeleteMapping
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RestController

// 缓存监控（对齐 routes.go /monitor/cache/*）：overview/getNames/getKeys/getValue/clear*。
// cacheKey 可含 : 和 /，用 {*cacheKey} 通配捕获剩余路径。
@RestController
@RequestMapping("/monitor/cache")
class CacheController(
    private val cacheService: CacheService,
    private val monitorService: MonitorService,
) {
    // 缓存概览 = Redis info payload（复用 MonitorService）
    @GetMapping
    @RequiresPermissions(["monitor:cache:list"])
    fun overview(): Any? = DataObj.create(monitorService.getRedisInfoPayload())

    @GetMapping("/getNames")
    @RequiresPermissions(["monitor:cache:list"])
    fun getNames(): Any? = DataObj.create(cacheService.getNames())

    @GetMapping("/getKeys/{cacheName}")
    @RequiresPermissions(["monitor:cache:list"])
    fun getKeys(@PathVariable cacheName: String): Any? = DataObj.create(cacheService.getKeys(cacheName))

    @GetMapping("/getValue/{cacheName}/{*cacheKey}")
    @RequiresPermissions(["monitor:cache:list"])
    fun getValue(@PathVariable cacheName: String, @PathVariable cacheKey: String): Any? =
        DataObj.create(cacheService.getValue(cacheName, cacheKey.trimStart('/')))

    @DeleteMapping("/clearCacheName/{cacheName}")
    @RequiresPermissions(["monitor:cache:remove"])
    fun clearCacheName(@PathVariable cacheName: String): Any? {
        cacheService.clearCacheName(cacheName)
        return com.qadmin.common.Ok.success()
    }

    @DeleteMapping("/clearCacheKey/{*cacheKey}")
    @RequiresPermissions(["monitor:cache:remove"])
    fun clearCacheKey(@PathVariable cacheKey: String): Any? {
        cacheService.clearCacheKey(cacheKey.trimStart('/'))
        return com.qadmin.common.Ok.success()
    }

    @DeleteMapping("/clearCacheAll")
    @RequiresPermissions(["monitor:cache:remove"])
    fun clearCacheAll(): Any? {
        cacheService.clearCacheAll()
        return com.qadmin.common.Ok.success()
    }
}
