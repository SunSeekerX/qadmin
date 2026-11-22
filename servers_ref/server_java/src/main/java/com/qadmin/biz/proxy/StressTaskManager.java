package com.qadmin.biz.proxy;

import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Consumer;

import com.qadmin.biz.proxy.ProxyStressService.StressRequest;
import com.qadmin.common.TenantContext;
import com.qadmin.modules.system.i18n.BizErrors;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Component;

// 压测任务管理器（对齐 Go StressTaskManager / NestJS 任务表）
// 进程内任务表（taskId→task），并发上限，订阅推送进度快照，10 分钟清理；ticket 关联用于 SSE 鉴权
@Component
public class StressTaskManager {

  private static final Logger log = LoggerFactory.getLogger(StressTaskManager.class);
  private static final SecureRandom RANDOM = new SecureRandom();
  private static final int MAX_CONCURRENT_TASKS = 5;

  private final ProxyStressService stressService;
  private final ProxyPoolService poolService;
  private final ProxyTenant tenant;
  private final Map<String, StressTask> tasks = new ConcurrentHashMap<>();
  private final Map<Integer, Set<String>> tenantTasks = new ConcurrentHashMap<>();
  private final ScheduledExecutorService cleaner = Executors.newSingleThreadScheduledExecutor(r -> {
    Thread t = new Thread(r, "stress-task-cleaner");
    t.setDaemon(true);
    return t;
  });

  public StressTaskManager(ProxyStressService stressService, ProxyPoolService poolService, ProxyTenant tenant) {
    this.stressService = stressService;
    this.poolService = poolService;
    this.tenant = tenant;
    cleaner.scheduleAtFixedRate(this::cleanup, 5, 5, TimeUnit.MINUTES);
  }

  // 任务状态
  static final class StressTask {
    final String id;
    final String ticket;
    final int tenantId;
    final StressRequest request;
    final long createdAt = System.currentTimeMillis();
    final AtomicBoolean cancelled = new AtomicBoolean(false);
    final List<Consumer<Map<String, Object>>> subs = new CopyOnWriteArrayList<>();
    volatile String status = "running"; // running / done / stopped / error
    volatile Map<String, Object> result;
    volatile String error;

    StressTask(String id, String ticket, StressRequest request, int tenantId) {
      this.id = id;
      this.ticket = ticket;
      this.request = request;
      this.tenantId = tenantId;
    }
  }

  private static String genId() {
    byte[] b = new byte[16];
    RANDOM.nextBytes(b);
    StringBuilder sb = new StringBuilder(32);
    for (byte x : b) sb.append(Character.forDigit((x >> 4) & 0xF, 16)).append(Character.forDigit(x & 0xF, 16));
    return sb.toString();
  }

  // 启动任务，返回 { taskId, ticket }；超并发上限抛异常
  public Map<String, Object> startTask(StressRequest req) {
    poolService.requireProxy(req.proxyId);
    int tenantId = tenant.id();
    long active = tasks.values().stream().filter(t -> "running".equals(t.status)).count();
    if (active >= MAX_CONCURRENT_TASKS) {
      throw new IllegalStateException("最多同时运行 " + MAX_CONCURRENT_TASKS + " 个压测任务");
    }
    String taskId = genId();
    String ticket = genId();
    StressTask task = new StressTask(taskId, ticket, req, tenantId);
    tasks.put(taskId, task);
    tenantTasks.computeIfAbsent(tenantId, k -> ConcurrentHashMap.newKeySet()).add(taskId);

    Thread worker = new Thread(() -> {
      try {
        Map<String, Object> result = TenantContext.runWithTenant(tenantId,
            () -> stressService.runStressTest(req, snap -> broadcast(task, snap), task.cancelled));
        if (task.cancelled.get()) {
          task.status = "stopped";
          task.result = result;
          broadcast(task, snap("stopped", result));
        } else {
          task.status = "done";
          task.result = result;
          broadcast(task, snap("done", result));
        }
      } catch (Exception e) {
        log.error("[proxy] 压测任务执行失败 taskId={}", taskId, e);
        task.status = "error";
        task.error = e.getMessage();
        broadcast(task, snap("error", Map.of("error", e.getMessage() == null ? "压测出错" : e.getMessage())));
      }
    }, "stress-task-" + taskId);
    worker.setDaemon(true);
    worker.start();

    Map<String, Object> resp = new LinkedHashMap<>();
    resp.put("taskId", taskId);
    resp.put("ticket", ticket);
    return resp;
  }

  // 停止任务（取消标志）
  public void stopTask(String taskId) {
    StressTask task = tasks.get(taskId);
    if (task == null || task.tenantId != tenant.id()) throw BizErrors.bizError("NOT_FOUND");
    if (!"running".equals(task.status)) throw new IllegalArgumentException("任务 " + taskId + " 状态为 " + task.status + "，无法停止");
    task.cancelled.set(true);
  }

  public StressTask getTask(String taskId) {
    return tasks.get(taskId);
  }

  // 运行中任务列表
  public List<Map<String, Object>> listRunningTasks() {
    List<Map<String, Object>> result = new ArrayList<>();
    for (String taskId : tenantTasks.getOrDefault(tenant.id(), Set.of())) {
      StressTask t = tasks.get(taskId);
      if (t == null) continue;
      if (!"running".equals(t.status)) continue;
      Map<String, Object> m = new LinkedHashMap<>();
      m.put("taskId", t.id);
      m.put("status", t.status);
      m.put("createdAt", t.createdAt);
      m.put("proxyId", t.request.proxyId);
      m.put("mode", t.request.mode);
      result.add(m);
    }
    return result;
  }

  // 订阅进度（返回取消订阅句柄）
  public Runnable subscribe(StressTask task, Consumer<Map<String, Object>> cb) {
    task.subs.add(cb);
    return () -> task.subs.remove(cb);
  }

  private void broadcast(StressTask task, Map<String, Object> snap) {
    for (Consumer<Map<String, Object>> cb : task.subs) {
      try { cb.accept(snap); } catch (Exception ignore) {}
    }
  }

  static Map<String, Object> snap(String type, Object data) {
    Map<String, Object> s = new LinkedHashMap<>();
    s.put("type", type);
    if (data != null) s.put("data", data);
    return s;
  }

  private void cleanup() {
    long now = System.currentTimeMillis();
    tasks.entrySet().removeIf(e -> {
      StressTask task = e.getValue();
      if ("running".equals(task.status) || now - task.createdAt <= 10 * 60 * 1000L) return false;
      Set<String> index = tenantTasks.get(task.tenantId);
      if (index != null) index.remove(task.id);
      return true;
    });
  }
}
