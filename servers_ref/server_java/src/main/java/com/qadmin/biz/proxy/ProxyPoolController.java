package com.qadmin.biz.proxy;

import java.io.IOException;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.qadmin.biz.proxy.StressTaskManager.StressTask;
import com.qadmin.biz.proxy.dto.ProxyDto;
import com.qadmin.biz.proxy.entity.ProxyGroup;
import com.qadmin.biz.proxy.entity.ProxyPool;
import com.qadmin.biz.proxy.entity.TlsFingerprintProfile;
import com.qadmin.common.DataObj;
import com.qadmin.common.Keep;
import com.qadmin.common.anno.Public;
import com.qadmin.common.anno.RequiresPermissions;
import com.fasterxml.jackson.databind.ObjectMapper;
import jakarta.validation.Valid;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter;

// 代理池管理控制器（对齐 NestJS proxy_pool.controller.ts，42 端点）
// 响应契约：列表 {rows,total}（PageTable）；详情/对象 DataObj.create；纯成功消息用 {message}（DataObj 包成 data.message）
// 权限：读接口仅 JWT；写接口 biz:proxy:add/edit/remove。SSE 端点 @Public + @Keep（ticket 鉴权，流式跳过响应包装）
@RestController
@RequestMapping("proxy")
public class ProxyPoolController {

  private final ProxyPoolService poolService;
  private final ProxyHealthService healthService;
  private final ProxyStatsChService statsChService;
  private final TlsFingerprintService tlsService;
  private final ProxyStressService stressService;
  private final StressTaskManager stressTaskManager;
  private final ObjectMapper mapper;

  public ProxyPoolController(ProxyPoolService poolService, ProxyHealthService healthService,
                             ProxyStatsChService statsChService, TlsFingerprintService tlsService,
                             ProxyStressService stressService, StressTaskManager stressTaskManager,
                             ObjectMapper mapper) {
    this.poolService = poolService;
    this.healthService = healthService;
    this.statsChService = statsChService;
    this.tlsService = tlsService;
    this.stressService = stressService;
    this.stressTaskManager = stressTaskManager;
    this.mapper = mapper;
  }

  // ========== 初始化 / 调试 ==========

  @GetMapping("/init")
  public DataObj<Map<String, Object>> init() {
    return DataObj.create(poolService.getInitData());
  }

  @GetMapping("/route-stats")
  public DataObj<Map<String, Object>> getRouteStats() {
    return DataObj.create(poolService.getRouteStats());
  }

  // ========== 代理列表 ==========
  // biz 模块分页/列表嵌套 res.data.rows/total（对齐 nav getCategoriesPaging，DataObj 包）
  @GetMapping("/list")
  public DataObj<Map<String, Object>> list(@RequestParam(required = false) String name,
                                           @RequestParam(required = false) Integer status,
                                           @RequestParam(required = false) Integer isHealthy,
                                           @RequestParam(required = false) Integer groupId,
                                           @RequestParam(required = false) Long pageNum,
                                           @RequestParam(required = false) Long pageSize) {
    return DataObj.create(poolService.findAll(name, status, isHealthy, groupId, pageNum, pageSize));
  }

  // ========== 批量删除（固定路径，必须在 :id 前）==========

  @DeleteMapping("/batch/{ids}")
  @RequiresPermissions("biz:proxy:remove")
  public DataObj<Map<String, Object>> deleteMany(@PathVariable String ids) {
    List<Integer> idArr = parseIds(ids);
    poolService.deleteMany(idArr);
    return DataObj.create(Map.of("message", "已删除 " + idArr.size() + " 个代理"));
  }

  @PostMapping("/health-check/all")
  @RequiresPermissions("biz:proxy:edit")
  public DataObj<Map<String, Object>> healthCheckAll() {
    boolean started = healthService.tryManualCheckAll();
    return DataObj.create(Map.of("started", started,
        "message", started ? "健康检查完成" : "已有健康检查在进行中，请稍后重试"));
  }

  // ========== 压测（固定路径，必须在 :id 前）==========

  @PostMapping("/stress-test")
  @RequiresPermissions("biz:proxy:edit")
  public DataObj<Map<String, Object>> stressTestStart(@RequestBody ProxyStressService.StressRequest body) {
    if (body.getProxyId() == null || body.getProxyId() <= 0) throw new com.qadmin.common.ApiException("proxyId 必填", 400);
    return DataObj.create(stressTaskManager.startTask(body));
  }

  // SSE 实时进度（ticket 认证，无需 JWT；@Keep 跳过响应包装）
  @Public
  @Keep
  @GetMapping("/stress-test/stream/{taskId}")
  public SseEmitter stressTestStream(@PathVariable String taskId, @RequestParam String ticket) {
    SseEmitter emitter = new SseEmitter(0L); // 不超时
    StressTask task = stressTaskManager.getTask(taskId);
    if (task == null) {
      try { emitter.send(SseEmitter.event().data("{\"type\":\"error\",\"data\":{\"error\":\"任务不存在\"}}")); } catch (IOException ignore) {}
      emitter.complete();
      return emitter;
    }
    if (ticket == null || !ticket.equals(task.ticket)) {
      try { emitter.send(SseEmitter.event().data("{\"type\":\"error\",\"data\":{\"error\":\"ticket 无效\"}}")); } catch (IOException ignore) {}
      emitter.complete();
      return emitter;
    }

    // 连接确认
    sendSnap(emitter, Map.of("type", "connected", "data", Map.of("taskId", taskId, "status", task.status)));

    // 任务已结束，直接补发结果后关闭
    if (!"running".equals(task.status)) {
      if (task.result != null) sendSnap(emitter, StressTaskManager.snap(task.status, task.result));
      else if (task.error != null) sendSnap(emitter, StressTaskManager.snap("error", Map.of("error", task.error)));
      emitter.complete();
      return emitter;
    }

    // 订阅进度；终态快照后关闭
    Runnable unsub = stressTaskManager.subscribe(task, snap -> {
      sendSnap(emitter, snap);
      String type = String.valueOf(snap.get("type"));
      if ("done".equals(type) || "error".equals(type) || "stopped".equals(type)) {
        emitter.complete();
      }
    });
    emitter.onCompletion(unsub);
    emitter.onTimeout(unsub);
    emitter.onError(e -> unsub.run());
    return emitter;
  }

  private void sendSnap(SseEmitter emitter, Map<String, Object> snap) {
    try {
      emitter.send(SseEmitter.event().data(mapper.writeValueAsString(snap)));
    } catch (Exception e) {
      emitter.completeWithError(e);
    }
  }

  @PostMapping("/stress-test/stop/{taskId}")
  @RequiresPermissions("biz:proxy:edit")
  public DataObj<Map<String, Object>> stressTestStop(@PathVariable String taskId) {
    stressTaskManager.stopTask(taskId);
    return DataObj.create(Map.of("message", "已停止"));
  }

  @GetMapping("/stress-test/tasks")
  public DataObj<List<Map<String, Object>>> stressTestTasks() {
    return DataObj.create(stressTaskManager.listRunningTasks());
  }

  @GetMapping("/stress-test/targets")
  public DataObj<List<Map<String, Object>>> stressTestTargets() {
    return DataObj.create(stressService.getPresetTargets());
  }

  // ========== 配置管理（固定路径，必须在 :id 前）==========

  @GetMapping("/config/health-check")
  public DataObj<Map<String, Object>> getHealthCheckConfig() {
    return DataObj.create(poolService.getHealthCheckConfig());
  }

  @PutMapping("/config/health-check")
  @RequiresPermissions("biz:proxy:edit")
  public DataObj<Map<String, Object>> updateHealthCheckConfig(@RequestBody ProxyDto.UpdateHealthCheckConfig dto) {
    return DataObj.create(poolService.updateHealthCheckConfig(dto));
  }

  @GetMapping("/config/transport")
  public DataObj<Map<String, Object>> getTransportConfig() {
    return DataObj.create(poolService.getTransportConfig());
  }

  @PutMapping("/config/transport")
  @RequiresPermissions("biz:proxy:edit")
  public DataObj<Map<String, Object>> updateTransportConfig(@RequestBody Map<String, Object> body) {
    return DataObj.create(poolService.updateTransportConfig(body));
  }

  // ========== 分组管理（固定路径，必须在 :id 前）==========

  @GetMapping("/group/list")
  public DataObj<Map<String, Object>> listGroups() {
    List<ProxyGroup> list = poolService.findAllGroups();
    return DataObj.create(Map.of("rows", list));
  }

  @PostMapping("/group")
  @RequiresPermissions("biz:proxy:add")
  public DataObj<Map<String, Object>> createGroup(@Valid @RequestBody ProxyDto.CreateProxyGroup dto) {
    ProxyGroup g = poolService.createGroup(dto);
    return DataObj.create(Map.of("id", g.getId(), "message", "创建成功"));
  }

  @PutMapping("/group/{id}")
  @RequiresPermissions("biz:proxy:edit")
  public DataObj<Map<String, Object>> updateGroup(@PathVariable Integer id, @RequestBody Map<String, Object> body) {
    poolService.updateGroup(id, body);
    return DataObj.create(Map.of("message", "更新成功"));
  }

  @DeleteMapping("/group/{id}")
  @RequiresPermissions("biz:proxy:remove")
  public DataObj<Map<String, Object>> deleteGroup(@PathVariable Integer id) {
    poolService.deleteGroup(id);
    return DataObj.create(Map.of("message", "删除成功"));
  }

  @PostMapping("/groups/batch")
  public DataObj<Map<Integer, List<Integer>>> getProxiesGroups(@RequestBody ProxyDto.ProxyIds dto) {
    return DataObj.create(poolService.getProxiesGroupIds(dto.getProxyIds()));
  }

  // ========== ClickHouse 统计（固定路径，必须在 :id 前；本端 CH 降级 503）==========

  @GetMapping("/stats/dashboard")
  public DataObj<Object> getDashboard(@RequestParam(required = false, defaultValue = "1h") String timeRange) {
    return DataObj.create(statsChService.queryDashboard(timeRange));
  }

  @GetMapping("/stats/switch-logs")
  public DataObj<Object> getSwitchLogs(@RequestParam(required = false) Integer proxyId,
                                       @RequestParam(required = false) String switchSource,
                                       @RequestParam(required = false) String contextKey,
                                       @RequestParam(required = false, defaultValue = "1") Integer pageNum,
                                       @RequestParam(required = false, defaultValue = "50") Integer pageSize) {
    return DataObj.create(statsChService.querySwitchLogs(proxyId, switchSource, contextKey, pageSize, pageNum));
  }

  // ========== TLS 指纹配置（固定路径，必须在 :id 前）==========

  @GetMapping("/tls-profiles/list")
  public DataObj<Map<String, Object>> listTlsProfiles() {
    List<TlsFingerprintProfile> list = tlsService.findAll();
    return DataObj.create(Map.of("rows", list));
  }

  @GetMapping("/tls-profiles/{id}")
  public DataObj<TlsFingerprintProfile> getTlsProfile(@PathVariable Integer id) {
    return DataObj.create(tlsService.findById(id));
  }

  @PostMapping("/tls-profiles")
  @RequiresPermissions("biz:proxy:add")
  public DataObj<Map<String, Object>> createTlsProfile(@Valid @RequestBody ProxyDto.CreateTlsProfile dto) {
    TlsFingerprintProfile p = tlsService.create(dto);
    return DataObj.create(Map.of("id", p.getId(), "message", "创建成功"));
  }

  @PutMapping("/tls-profiles/{id}")
  @RequiresPermissions("biz:proxy:edit")
  public DataObj<Map<String, Object>> updateTlsProfile(@PathVariable Integer id, @RequestBody ProxyDto.CreateTlsProfile dto) {
    tlsService.update(id, dto);
    return DataObj.create(Map.of("message", "更新成功"));
  }

  @DeleteMapping("/tls-profiles/{id}")
  @RequiresPermissions("biz:proxy:remove")
  public DataObj<Map<String, Object>> deleteTlsProfile(@PathVariable Integer id) {
    tlsService.remove(id);
    return DataObj.create(Map.of("message", "删除成功"));
  }

  @PostMapping("/tls-profiles/test")
  @RequiresPermissions("biz:proxy:edit")
  public DataObj<Map<String, Object>> testTlsProfile(@Valid @RequestBody ProxyDto.TestTlsProfile dto) {
    return DataObj.create(tlsService.testProfile(dto.getHost(), dto.getPort(), dto.getProfileId()));
  }

  // ========== 批量检查 URL（固定路径，必须在 :id 前）==========

  @PostMapping("/batch-check")
  @RequiresPermissions("biz:proxy:edit")
  public DataObj<Map<String, Object>> batchCheckUrls(@RequestBody ProxyDto.BatchCheckUrls dto) {
    List<String> urls = dto.getUrls();
    if (urls == null || urls.isEmpty()) {
      return DataObj.create(Map.of("results", List.of(), "truncated", false, "total", 0, "checked", 0));
    }
    boolean truncated = urls.size() > 100;
    List<String> capped = truncated ? urls.subList(0, 100) : urls;
    List<Map<String, Object>> results = healthService.checkProxyUrls(capped);
    Map<String, Object> r = new LinkedHashMap<>();
    r.put("results", results);
    r.put("truncated", truncated);
    r.put("total", urls.size());
    r.put("checked", capped.size());
    return DataObj.create(r);
  }

  // ========== :id 参数路由（放在所有固定路径之后）==========

  @GetMapping("/{id}")
  public DataObj<ProxyPool> getById(@PathVariable Integer id) {
    return DataObj.create(poolService.findById(id));
  }

  @GetMapping("/{id}/context-stats")
  public DataObj<Map<String, Object>> getContextStats(@PathVariable Integer id) {
    return DataObj.create(poolService.getProxyContextStats(id));
  }

  @PostMapping
  @RequiresPermissions("biz:proxy:add")
  public DataObj<Map<String, Object>> create(@Valid @RequestBody ProxyDto.CreateProxy dto) {
    ProxyPool p = poolService.create(dto);
    return DataObj.create(Map.of("id", p.getId(), "message", "创建成功"));
  }

  @PostMapping("/batch")
  @RequiresPermissions("biz:proxy:add")
  public DataObj<Map<String, Object>> createMany(@RequestBody ProxyDto.BatchCreate dto) {
    Map<String, Object> result = poolService.createMany(dto.getItems());
    int created = ((Number) result.get("created")).intValue();
    int failed = ((Number) result.get("failed")).intValue();
    String msg = failed > 0 ? "已创建 " + created + " 个，失败 " + failed + " 个" : "已创建 " + created + " 个代理";
    Map<String, Object> r = new LinkedHashMap<>(result);
    r.put("message", msg);
    return DataObj.create(r);
  }

  @PutMapping("/{id}")
  @RequiresPermissions("biz:proxy:edit")
  public DataObj<Map<String, Object>> update(@PathVariable Integer id, @RequestBody Map<String, Object> body) {
    poolService.update(id, body);
    return DataObj.create(Map.of("message", "更新成功"));
  }

  @DeleteMapping("/{id}")
  @RequiresPermissions("biz:proxy:remove")
  public DataObj<Map<String, Object>> delete(@PathVariable Integer id) {
    poolService.delete(id);
    return DataObj.create(Map.of("message", "删除成功"));
  }

  @PostMapping("/{id}/health-check")
  @RequiresPermissions("biz:proxy:edit")
  public DataObj<Map<String, Object>> healthCheck(@PathVariable Integer id) {
    return DataObj.create(healthService.checkProxyById(id));
  }

  @PostMapping("/{id}/quality-check")
  @RequiresPermissions("biz:proxy:edit")
  public DataObj<Map<String, Object>> qualityCheck(@PathVariable Integer id) {
    return DataObj.create(healthService.checkProxyQuality(id));
  }

  @GetMapping("/{id}/health-history")
  public DataObj<List<Map<String, Object>>> getHealthHistory(@PathVariable Integer id) {
    return DataObj.create(healthService.getHealthHistory(id));
  }

  @DeleteMapping("/{id}/health-history")
  @RequiresPermissions("biz:proxy:remove")
  public DataObj<Map<String, Object>> clearHealthHistory(@PathVariable Integer id) {
    healthService.clearHealthHistory(id);
    return DataObj.create(Map.of("message", "已清除"));
  }

  @GetMapping("/{id}/groups")
  public DataObj<Map<String, Object>> getProxyGroups(@PathVariable Integer id) {
    return DataObj.create(Map.of("groupIds", poolService.getProxyGroupIds(id)));
  }

  @PutMapping("/{id}/groups")
  @RequiresPermissions("biz:proxy:edit")
  public DataObj<Map<String, Object>> setProxyGroups(@PathVariable Integer id, @RequestBody ProxyDto.SetGroups dto) {
    poolService.setProxyGroups(id, dto.getGroupIds() == null ? List.of() : dto.getGroupIds());
    return DataObj.create(Map.of("message", "设置成功"));
  }

  @GetMapping("/{id}/latency-trend")
  public DataObj<Object> getLatencyTrend(@PathVariable Integer id,
                                         @RequestParam(required = false, defaultValue = "1h") String timeRange,
                                         @RequestParam(required = false) String contextKey) {
    return DataObj.create(statsChService.queryLatencyTrend(id, timeRange, contextKey));
  }

  @GetMapping("/{id}/context-history")
  public DataObj<Object> getContextHistory(@PathVariable Integer id,
                                           @RequestParam(required = false, defaultValue = "1h") String timeRange) {
    return DataObj.create(statsChService.queryContextHistory(id, timeRange));
  }

  // body → id 列表：逗号串 "1,2,3"
  private List<Integer> parseIds(String ids) {
    List<Integer> list = new ArrayList<>();
    if (ids == null || ids.isEmpty()) return list;
    for (String s : ids.split(",")) {
      String t = s.trim();
      if (!t.isEmpty()) list.add(Integer.valueOf(t));
    }
    return list;
  }
}
