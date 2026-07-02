package com.qadmin.modules.monitor;

import java.io.BufferedReader;
import java.io.FileReader;
import java.lang.management.ManagementFactory;
import java.lang.management.MemoryMXBean;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Deque;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import javax.sql.DataSource;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import com.zaxxer.hikari.HikariDataSource;
import jakarta.annotation.PostConstruct;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Service;

// Worker 指标采样 + 跨实例聚合（process/trends 快照源、worker 列表、metrics/trends 聚合）
// 本进程指标用 JVM MXBean + /proc 采集；快照写 SysRedisKeys.workerSnapshot(...) EX60 供其它实例聚合
// 字段对齐 server_go monitor_service.go：memory{rss,heapUsed,heapTotal,heapSizeLimit,external,arrayBuffers}/cpu{percent}/uptime/gc/eventLoop/mysql/mysqlPools
@Service
public class WorkerSnapshotService {

  private static final Logger log = LoggerFactory.getLogger(WorkerSnapshotService.class);
  // 趋势历史最大样本数（30 分钟 x 每 10 秒 = 180）
  private static final int MAX_SAMPLES = 180;

  private final RedisService redis;
  private final ObjectMapper mapper;
  private final WorkerRegistryService registry;
  private final DataSource dataSource;
  private final MemoryMXBean memoryBean = ManagementFactory.getMemoryMXBean();
  private final long startTimeMs = ManagementFactory.getRuntimeMXBean().getStartTime();

  // 趋势历史（本进程内存环形）
  private final Deque<Map<String, Object>> eventLoopHistory = new ArrayDeque<>();
  private final Deque<Map<String, Object>> memoryHistory = new ArrayDeque<>();
  private final Deque<Map<String, Object>> mysqlPoolHistory = new ArrayDeque<>();
  private final Object trendLock = new Object();

  // CPU 占用采样上次值（用于增量算百分比）
  private long lastCpuTicks = readProcessCpuTicks();
  private long lastCpuTimeMs = System.currentTimeMillis();
  private final double clkTck = readClkTck();

  public WorkerSnapshotService(RedisService redis, ObjectMapper mapper,
                               WorkerRegistryService registry, DataSource dataSource) {
    this.redis = redis;
    this.mapper = mapper;
    this.registry = registry;
    this.dataSource = dataSource;
  }

  // ========== 快照采样调度（每 10s 写 process/trends 到 Redis EX60，供跨实例聚合）==========

  // 启动即采一次（对齐 Go registerWorker 后立刻 recordWorkerSample，避免首 10s 远端无快照）
  @PostConstruct
  public void warmSnapshot() {
    persistSnapshots();
  }

  // 每 10s 采样并写 Redis（与 WorkerRegistryService 心跳同频）
  @Scheduled(fixedRate = 10000)
  public void scheduledSnapshot() {
    persistSnapshots();
  }

  // 采样一份 process/trends 快照，写 workerSnapshot key EX60
  private void persistSnapshots() {
    Map<String, String> snapshots = sampleSnapshots();
    String trends = snapshots.get("trends");
    String process = snapshots.get("process");
    String selfId = registry.getWorkerId();
    if (trends != null) redis.setEx(SysRedisKeys.workerSnapshot(selfId, "trends"), trends, SysRedisKeys.TTL_SNAPSHOT);
    if (process != null) redis.setEx(SysRedisKeys.workerSnapshot(selfId, "process"), process, SysRedisKeys.TTL_SNAPSHOT);
  }

  // ========== 本进程指标快照（供 WorkerRegistryService 写 Redis）==========

  // 采样一次并刷新趋势历史，返回 {trends快照, process快照} 两份 JSON 串
  public Map<String, String> sampleSnapshots() {
    Map<String, Object> metrics = getWorkerMetricSnapshot();
    long now = System.currentTimeMillis();

    @SuppressWarnings("unchecked")
    Map<String, Object> mem = (Map<String, Object>) metrics.get("memory");
    @SuppressWarnings("unchecked")
    Map<String, Object> el = (Map<String, Object>) metrics.get("eventLoop");
    @SuppressWarnings("unchecked")
    Map<String, Object> mysql = (Map<String, Object>) metrics.get("mysql");

    Map<String, Object> trendsSnapshot;
    synchronized (trendLock) {
      pushCapped(eventLoopHistory, mapOf("timestamp", now,
          "mean", el.get("mean"), "p50", el.get("p50"), "p99", el.get("p99"), "max", el.get("max")));
      pushCapped(memoryHistory, mapOf("timestamp", now,
          "rss", mem.get("rss"), "heapUsed", mem.get("heapUsed"), "heapTotal", mem.get("heapTotal")));
      pushCapped(mysqlPoolHistory, mapOf("timestamp", now,
          "total", mysql.get("total"), "free", mysql.get("free"), "queued", mysql.get("queued")));
      trendsSnapshot = mapOf(
          "eventLoop", new ArrayList<>(eventLoopHistory),
          "memory", new ArrayList<>(memoryHistory),
          "mysqlPool", new ArrayList<>(mysqlPoolHistory));
    }

    Map<String, Object> processSnapshot = new LinkedHashMap<>();
    processSnapshot.put("memory", metrics.get("memory"));
    processSnapshot.put("cpu", metrics.get("cpu"));
    processSnapshot.put("uptime", metrics.get("uptime"));
    processSnapshot.put("handles", metrics.get("handles"));
    processSnapshot.put("requests", 0);
    processSnapshot.put("nativeContexts", 0);
    processSnapshot.put("gc", metrics.get("gc"));
    processSnapshot.put("eventLoop", metrics.get("eventLoop"));
    processSnapshot.put("mysql", metrics.get("mysql"));
    processSnapshot.put("mysqlPools", metrics.get("mysqlPools"));
    processSnapshot.put("mysqlServer", mapOf(
        "threadsConnected", 0, "threadsRunning", 0, "questions", 0, "slowQueries", 0,
        "innodbRowLockWaits", 0, "innodbRowLockTimeAvg", 0, "abortedConnects", 0, "abortedClients", 0));
    processSnapshot.put("redis", new LinkedHashMap<>());

    Map<String, String> result = new LinkedHashMap<>();
    try {
      result.put("trends", mapper.writeValueAsString(trendsSnapshot));
      result.put("process", mapper.writeValueAsString(processSnapshot));
    } catch (Exception e) {
      log.warn("[worker] 序列化快照失败", e);
    }
    return result;
  }

  // 本进程指标：memory/cpu/uptime/handles/eventLoop/mysql/mysqlPools/gc（JVM MXBean + Hikari pool）
  public Map<String, Object> getWorkerMetricSnapshot() {
    var heap = memoryBean.getHeapMemoryUsage();
    var nonHeap = memoryBean.getNonHeapMemoryUsage();
    long rss = readProcessRssBytes();

    Map<String, Object> memory = new LinkedHashMap<>();
    memory.put("rss", rss);
    memory.put("heapUsed", heap.getUsed());
    memory.put("heapTotal", heap.getCommitted());
    memory.put("heapSizeLimit", heap.getMax());
    memory.put("external", nonHeap.getUsed());
    memory.put("arrayBuffers", 0L);

    Map<String, Object> cpu = new LinkedHashMap<>();
    cpu.put("percent", round2(readCpuPercent()));

    // JVM 无事件循环：用 0 占位（对齐字段，跨语言聚合不报错）
    Map<String, Object> eventLoop = mapOf("mean", 0, "p50", 0, "p99", 0, "max", 0);

    int[] pool = readPoolStats();
    Map<String, Object> mysqlDefault = mapOf(
        "total", pool[0], "free", pool[1], "queued", pool[2], "limit", pool[3]);
    Map<String, Object> mysql = mapOf("total", pool[0], "free", pool[1], "queued", pool[2], "limit", pool[3]);
    Map<String, Object> mysqlPools = mapOf("default", mysqlDefault);

    long[] gcRaw = readGc();
    Map<String, Object> gc = new LinkedHashMap<>();
    gc.put("majorCount", gcRaw[0]);
    gc.put("minorCount", 0);
    gc.put("lastPauseMs", 0.0);
    gc.put("maxPauseMs", 0.0);
    gc.put("totalPauseMs", (double) gcRaw[1]);

    Map<String, Object> result = new LinkedHashMap<>();
    result.put("memory", memory);
    result.put("cpu", cpu);
    result.put("uptime", (System.currentTimeMillis() - startTimeMs) / 1000);
    result.put("handles", ManagementFactory.getThreadMXBean().getThreadCount());
    result.put("eventLoop", eventLoop);
    result.put("mysql", mysql);
    result.put("mysqlPools", mysqlPools);
    result.put("gc", gc);
    return result;
  }

  // ========== 跨实例聚合 ==========

  // GET /monitor/worker/metrics：本进程内存指标 + 其它进程读 process 快照，slots 聚合
  public Map<String, Object> getAllWorkerMetrics() {
    List<Map<String, Object>> workerList = registry.getWorkerList();
    String selfId = registry.getWorkerId();

    Map<String, Object> metrics = new LinkedHashMap<>();
    metrics.put(selfId, getWorkerMetricSnapshot());
    Map<String, Object> slots = new LinkedHashMap<>();

    for (Map<String, Object> worker : workerList) {
      String wid = String.valueOf(worker.get("id"));
      if (wid.equals(selfId)) continue;
      String processRaw = redis.get(SysRedisKeys.workerSnapshot(wid, "process"));
      if (processRaw != null && !processRaw.isEmpty()) {
        try {
          metrics.put(wid, mapper.readValue(processRaw, Map.class));
        } catch (Exception e) {
          log.warn("[worker] 解析远端 process 快照失败 workerId={}", wid, e);
        }
      }
      String slotsRaw = redis.get(SysRedisKeys.workerSnapshot(wid, "slots"));
      if (slotsRaw != null && !slotsRaw.isEmpty()) {
        try {
          Map<String, Object> slotData = mapper.readValue(slotsRaw, Map.class);
          slots.put(wid, normalizeSlots(slotData));
        } catch (Exception e) {
          log.warn("[worker] 解析远端 slots 快照失败 workerId={}", wid, e);
        }
      }
    }

    List<Map<String, Object>> workers = new ArrayList<>();
    for (Map<String, Object> worker : workerList) {
      String wid = String.valueOf(worker.get("id"));
      Map<String, Object> item = new LinkedHashMap<>();
      item.put("id", wid);
      item.put("lang", worker.get("lang"));
      item.put("pid", worker.get("pid"));
      item.put("hostname", worker.get("hostname"));
      item.put("startedAt", worker.get("startedAt"));
      item.put("hasMetrics", metrics.containsKey(wid));
      item.put("hasSlots", slots.containsKey(wid));
      workers.add(item);
    }

    Map<String, Object> result = new LinkedHashMap<>();
    result.put("workers", workers);
    result.put("metrics", metrics);
    result.put("slots", slots);
    return result;
  }

  // 兼容两种 slots 格式（直接 totalConcurrent/totalWaiting 或 NestJS slots[].c/waiting[].w）
  private Map<String, Object> normalizeSlots(Map<String, Object> slotData) {
    if (slotData.containsKey("totalConcurrent")) return slotData;
    long totalConc = 0;
    Object slotsObj = slotData.get("slots");
    if (slotsObj instanceof List<?> arr) {
      for (Object item : arr) {
        if (item instanceof Map<?, ?> m && m.get("c") instanceof Number n) totalConc += n.longValue();
      }
    }
    long totalWait = 0;
    Object waitingObj = slotData.get("waiting");
    if (waitingObj instanceof List<?> arr) {
      for (Object item : arr) {
        if (item instanceof Map<?, ?> m && m.get("w") instanceof Number n) totalWait += n.longValue();
      }
    }
    return mapOf("totalConcurrent", totalConc, "totalWaiting", totalWait);
  }

  // GET /monitor/worker/trends（workerId 空时本进程趋势）
  public Map<String, Object> getLocalTrends() {
    synchronized (trendLock) {
      return mapOf(
          "eventLoop", new ArrayList<>(eventLoopHistory),
          "memory", new ArrayList<>(memoryHistory),
          "mysqlPool", new ArrayList<>(mysqlPoolHistory));
    }
  }

  // GET /monitor/worker/trends?workerId=xxx|all：聚合本地 + 远端 trends 快照
  public Map<String, Object> getWorkerTrends(String workerId) {
    Map<String, Object> result = new LinkedHashMap<>();
    String selfId = registry.getWorkerId();

    boolean wantLocal = workerId == null || workerId.isEmpty() || "all".equals(workerId) || selfId.equals(workerId);
    if (wantLocal) result.put(selfId, getLocalTrends());

    List<String> targetIds = new ArrayList<>();
    if (workerId != null && !workerId.isEmpty() && !"all".equals(workerId)) {
      if (!selfId.equals(workerId)) targetIds.add(workerId);
    } else {
      for (Map<String, Object> worker : registry.getWorkerList()) {
        String wid = String.valueOf(worker.get("id"));
        if (!wid.equals(selfId)) targetIds.add(wid);
      }
    }
    for (String wid : targetIds) {
      String raw = redis.get(SysRedisKeys.workerSnapshot(wid, "trends"));
      if (raw == null || raw.isEmpty()) continue;
      try {
        result.put(wid, mapper.readValue(raw, Map.class));
      } catch (Exception e) {
        log.warn("[worker] 解析远端 trends 快照失败 workerId={}", wid, e);
      }
    }
    return result;
  }

  // ========== 采集底层 ==========

  // Hikari 连接池：{total活跃+空闲, free空闲, queued等待, limit上限}
  private int[] readPoolStats() {
    try {
      if (dataSource instanceof HikariDataSource hikari) {
        var mx = hikari.getHikariPoolMXBean();
        if (mx != null) {
          int active = mx.getActiveConnections();
          int idle = mx.getIdleConnections();
          int waiting = mx.getThreadsAwaitingConnection();
          int limit = hikari.getMaximumPoolSize();
          return new int[]{active + idle, idle, waiting, limit};
        }
      }
    } catch (Exception e) {
      log.debug("[worker] 读取连接池统计失败: {}", e.getMessage());
    }
    return new int[]{0, 0, 0, 0};
  }

  // 进程 CPU 占用%（不除核数，对齐 Go/Rust 口径）
  private double readCpuPercent() {
    long current = readProcessCpuTicks();
    long now = System.currentTimeMillis();
    double elapsedSec = (now - lastCpuTimeMs) / 1000.0;
    double percent = 0;
    if (elapsedSec > 0 && clkTck > 0) {
      percent = (current - lastCpuTicks) / clkTck / elapsedSec * 100;
    }
    lastCpuTicks = current;
    lastCpuTimeMs = now;
    return percent < 0 ? 0 : percent;
  }

  // /proc/self/stat utime+stime（ticks）
  private long readProcessCpuTicks() {
    try {
      String stat = Files.readString(Path.of("/proc/self/stat"));
      String[] fields = stat.split("\\s+");
      if (fields.length >= 15) {
        return Long.parseLong(fields[13]) + Long.parseLong(fields[14]);
      }
    } catch (Exception ignored) {
    }
    return 0;
  }

  private double readClkTck() {
    // Linux 默认 100 Hz（USER_HZ），无 sysconf 入口时用默认
    return 100.0;
  }

  private long readProcessRssBytes() {
    try (BufferedReader reader = new BufferedReader(new FileReader("/proc/self/status"))) {
      String line;
      while ((line = reader.readLine()) != null) {
        if (line.startsWith("VmRSS:")) {
          String[] fields = line.split("\\s+");
          if (fields.length >= 2) return Long.parseLong(fields[1]) * 1024;
        }
      }
    } catch (Exception ignored) {
    }
    return 0;
  }

  private long[] readGc() {
    long count = 0;
    long timeMs = 0;
    for (var bean : ManagementFactory.getGarbageCollectorMXBeans()) {
      long c = bean.getCollectionCount();
      long t = bean.getCollectionTime();
      if (c > 0) count += c;
      if (t > 0) timeMs += t;
    }
    return new long[]{count, timeMs};
  }

  // ========== 工具 ==========

  private void pushCapped(Deque<Map<String, Object>> deque, Map<String, Object> sample) {
    deque.addLast(sample);
    while (deque.size() > MAX_SAMPLES) deque.pollFirst();
  }

  private double round2(double v) {
    return Math.round(v * 100.0) / 100.0;
  }

  private Map<String, Object> mapOf(Object... kv) {
    Map<String, Object> m = new LinkedHashMap<>();
    for (int i = 0; i + 1 < kv.length; i += 2) m.put(String.valueOf(kv[i]), kv[i + 1]);
    return m;
  }
}
