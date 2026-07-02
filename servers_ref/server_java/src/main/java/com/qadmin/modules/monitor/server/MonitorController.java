package com.qadmin.modules.monitor.server;

import java.util.Map;

import com.qadmin.common.DataObj;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.common.anno.RequiresRoles;
import com.qadmin.modules.monitor.WorkerRegistryService;
import com.qadmin.modules.monitor.WorkerSnapshotService;
import com.qadmin.modules.monitor.database.DatabaseService;
import jakarta.servlet.http.HttpServletRequest;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;

// 系统监控控制器（dashboard/server/cache/database/resource/worker）
// 端点 + 响应字段严格对齐 server_go routes.go 与 monitor_handler.go；返回值经 GlobalResponseAdvice 扁平包装
@RestController
@RequestMapping("monitor")
public class MonitorController {

  private final MonitorService monitorService;
  private final DatabaseService databaseService;
  private final CacheService cacheService;
  private final WorkerSnapshotService workerSnapshot;
  private final WorkerRegistryService workerRegistry;

  public MonitorController(MonitorService monitorService, DatabaseService databaseService,
                          CacheService cacheService, WorkerSnapshotService workerSnapshot,
                          WorkerRegistryService workerRegistry) {
    this.monitorService = monitorService;
    this.databaseService = databaseService;
    this.cacheService = cacheService;
    this.workerSnapshot = workerSnapshot;
    this.workerRegistry = workerRegistry;
  }

  // ========== Dashboard ==========

  // GET /monitor/dashboard：server + mysql + redis + process + cluster（敏感运维面，需 monitor:dashboard:query）
  @GetMapping("/dashboard")
  @RequiresPermissions("monitor:dashboard:query")
  public DataObj<?> dashboard() {
    return DataObj.create(monitorService.getDashboard());
  }

  // ========== Cache ==========

  // GET /monitor/cache：dbSize + commandStats + info
  @GetMapping("/cache")
  @RequiresPermissions("monitor:cache:list")
  public DataObj<?> cacheOverview() {
    return DataObj.create(monitorService.getRedisInfoPayload());
  }

  @GetMapping("/cache/getNames")
  @RequiresPermissions("monitor:cache:list")
  public DataObj<?> cacheNames() {
    return DataObj.create(cacheService.getNames());
  }

  @GetMapping("/cache/getKeys/{cacheName}")
  @RequiresPermissions("monitor:cache:list")
  public DataObj<?> cacheKeys(@PathVariable String cacheName) {
    return DataObj.create(cacheService.getKeys(cacheName));
  }

  // *cacheKey 通配：cacheKey 可含斜杠/冒号，取 ** 路径段
  @GetMapping("/cache/getValue/{cacheName}/**")
  @RequiresPermissions("monitor:cache:list")
  public DataObj<?> cacheValue(@PathVariable String cacheName, HttpServletRequest request) {
    String cacheKey = extractWildcard(request, "/monitor/cache/getValue/" + cacheName + "/");
    return DataObj.create(cacheService.getValue(cacheName, cacheKey));
  }

  @DeleteMapping("/cache/clearCacheName/{cacheName}")
  @RequiresPermissions("monitor:cache:remove")
  public Object clearCacheName(@PathVariable String cacheName) {
    cacheService.clearCacheName(cacheName);
    return com.qadmin.common.Ok.success();
  }

  @DeleteMapping("/cache/clearCacheKey/**")
  @RequiresPermissions("monitor:cache:remove")
  public Object clearCacheKey(HttpServletRequest request) {
    String cacheKey = extractWildcard(request, "/monitor/cache/clearCacheKey/");
    cacheService.clearCacheKey(cacheKey);
    return com.qadmin.common.Ok.success();
  }

  @DeleteMapping("/cache/clearCacheAll")
  @RequiresPermissions("monitor:cache:remove")
  public Object clearCacheAll() {
    cacheService.clearCacheAll();
    return com.qadmin.common.Ok.success();
  }

  // ========== Database ==========
  // 数据库行浏览=全库读(含 user 表 MD5+salt、sms/mail/social/file 凭据)，锁超管(@RequiresRoles("admin"))
  // 对齐 NestJS mon_database.controller.ts / Go routes.go / Rust lib.rs；聚合资源指标仍走 monitor:resource:list

  @GetMapping("/database/tables")
  @RequiresRoles("admin")
  public DataObj<?> listTables() {
    return DataObj.create(databaseService.listTables());
  }

  @GetMapping("/database/columns/{tableName}")
  @RequiresRoles("admin")
  public DataObj<?> getColumns(@PathVariable String tableName) {
    return DataObj.create(databaseService.getColumns(tableName));
  }

  @GetMapping("/database/indexes/{tableName}")
  @RequiresRoles("admin")
  public DataObj<?> getIndexes(@PathVariable String tableName) {
    return DataObj.create(databaseService.getIndexes(tableName));
  }

  @GetMapping("/database/data/{tableName}")
  @RequiresRoles("admin")
  public DataObj<?> getTableData(@PathVariable String tableName,
                              @RequestParam(defaultValue = "1") int pageNum,
                              @RequestParam(defaultValue = "100") int pageSize,
                              @RequestParam(required = false) String filterColumn,
                              @RequestParam(required = false) String filterValue,
                              @RequestParam(defaultValue = "like") String filterMode,
                              @RequestParam(required = false) String orderByColumn,
                              @RequestParam(required = false) String isAsc) {
    return DataObj.create(databaseService.getTableData(
        tableName, pageNum, pageSize, filterColumn, filterValue, filterMode, orderByColumn, isAsc));
  }

  @GetMapping("/database/create-sql/{tableName}")
  @RequiresRoles("admin")
  public DataObj<?> getCreateSql(@PathVariable String tableName) {
    return DataObj.create(databaseService.getCreateSql(tableName));
  }

  // ========== Resource ==========

  @GetMapping("/resource/table-sizes")
  @RequiresPermissions("monitor:resource:list")
  public DataObj<?> tableSizes() {
    return DataObj.create(monitorService.getLatestTableSizes());
  }

  @GetMapping("/resource/table-sizes/trend")
  @RequiresPermissions("monitor:resource:list")
  public DataObj<?> tableSizeTrend(@RequestParam(required = false) String tableName,
                                @RequestParam(defaultValue = "7") int days) {
    return DataObj.create(monitorService.getTableSizeTrend(tableName, days));
  }

  @GetMapping("/resource/redis-memory")
  @RequiresPermissions("monitor:resource:list")
  public DataObj<?> redisMemory() {
    return DataObj.create(monitorService.getLatestRedisMemory());
  }

  @GetMapping("/resource/redis-memory/history")
  @RequiresPermissions("monitor:resource:list")
  public DataObj<?> redisMemoryHistory(@RequestParam(defaultValue = "24") long limit) {
    return DataObj.create(monitorService.getRedisMemoryHistory(limit));
  }

  // ========== Worker ==========

  // GET /monitor/worker/list：跨语言 worker 列表（心跳判在线）
  @GetMapping("/worker/list")
  @RequiresPermissions("monitor:resource:list")
  public DataObj<?> workerList() {
    return DataObj.create(workerRegistry.getWorkerList());
  }

  // GET /monitor/worker/metrics：{workers, metrics, slots} 跨实例聚合
  @GetMapping("/worker/metrics")
  @RequiresPermissions("monitor:resource:list")
  public DataObj<?> workerMetrics() {
    return DataObj.create(workerSnapshot.getAllWorkerMetrics());
  }

  // GET /monitor/worker/trends：workerId 空→本进程；=self→本进程；=all→全集 map；指定→取该 id 项
  @GetMapping("/worker/trends")
  @RequiresPermissions("monitor:resource:list")
  public DataObj<?> workerTrends(@RequestParam(required = false) String workerId) {
    String selfId = workerRegistry.getWorkerId();
    if (workerId == null || workerId.isEmpty() || selfId.equals(workerId)) {
      return DataObj.create(workerSnapshot.getLocalTrends());
    }
    if ("all".equals(workerId)) {
      return DataObj.create(workerSnapshot.getWorkerTrends(workerId));
    }
    Map<String, Object> all = workerSnapshot.getWorkerTrends(workerId);
    return DataObj.create(all.get(workerId));
  }

  // 从请求 URI 提取通配段（getValue/clearCacheKey 的 *cacheKey），还原冒号分隔的完整 Redis key
  private String extractWildcard(HttpServletRequest request, String prefix) {
    String uri = request.getRequestURI();
    String context = request.getContextPath();
    if (context != null && !context.isEmpty() && uri.startsWith(context)) uri = uri.substring(context.length());
    int idx = uri.indexOf(prefix);
    if (idx < 0) return "";
    return uri.substring(idx + prefix.length());
  }
}
