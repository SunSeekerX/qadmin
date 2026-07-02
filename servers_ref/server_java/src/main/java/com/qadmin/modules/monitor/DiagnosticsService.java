package com.qadmin.modules.monitor;

import java.lang.management.ManagementFactory;
import java.lang.management.RuntimeMXBean;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.SecureRandom;
import java.time.Duration;
import java.time.Instant;
import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.qadmin.common.ApiException;
import com.qadmin.config.AppProperties;
import com.qadmin.modules.system.config.entity.Config;
import com.qadmin.modules.system.config.mapper.ConfigMapper;
import com.qadmin.shared.RedisService;
import com.sun.management.OperatingSystemMXBean;
import jdk.jfr.Recording;
import jdk.jfr.consumer.RecordedEvent;
import jdk.jfr.consumer.RecordedFrame;
import jdk.jfr.consumer.RecordedMethod;
import jdk.jfr.consumer.RecordedStackTrace;
import jdk.jfr.consumer.RecordingFile;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.data.redis.connection.RedisConnection;
import org.springframework.stereotype.Service;

// 系统底座级性能诊断（对齐 NestJS MonDiagnosticsService）：CPU 采样 / 实时实测指标 / AI 诊断报告 / 诊断 Key
// CPU 采样用 JDK 自带 JFR（Java Flight Recorder，jdk.jfr，无第三方依赖）：采 jdk.ExecutionSample 事件，按栈顶方法聚合自身耗时占比 top N
// realtime/进程指标复用 com.sun.management.OperatingSystemMXBean + MemoryMXBean/RuntimeMXBean，与本端既有采集口径一致
// diag-key 存 sys_config(configKey=mon_diag_api_key)，公开通道开关走 AppProperties.monDiagPublicEnabled
@Service
public class DiagnosticsService {

  private static final Logger log = LoggerFactory.getLogger(DiagnosticsService.class);
  // diag-key 的 sys_config 键名（跨后端契约逐字一致）
  private static final String DIAG_KEY_CONFIG = "mon_diag_api_key";
  private static final SecureRandom RANDOM = new SecureRandom();

  private final WorkerSnapshotService workerSnapshot;
  private final WorkerRegistryService workerRegistry;
  private final RedisService redis;
  private final ConfigMapper configMapper;
  private final AppProperties props;
  private final OperatingSystemMXBean osBean =
      (OperatingSystemMXBean) ManagementFactory.getOperatingSystemMXBean();
  private final RuntimeMXBean runtimeBean = ManagementFactory.getRuntimeMXBean();

  // 同一时刻只允许一个 CPU 采样（JFR 单 Recording 即可，但限制并发避免叠加开销与文件竞争）
  private volatile boolean cpuProfileRunning = false;

  public DiagnosticsService(WorkerSnapshotService workerSnapshot, WorkerRegistryService workerRegistry,
                            RedisService redis, ConfigMapper configMapper, AppProperties props) {
    this.workerSnapshot = workerSnapshot;
    this.workerRegistry = workerRegistry;
    this.redis = redis;
    this.configMapper = configMapper;
    this.props = props;
  }

  // ========== CPU Profile（JFR 采样分析）==========

  // 采 seconds 秒：起一个 JFR Recording 只开 jdk.ExecutionSample，停后 dump 到临时文件再解析
  // 按「栈顶方法」聚合命中次数近似自身耗时(self time)，占比 top N + 类/方法源码位置，结构对齐 NestJS runCpuProfile
  public Map<String, Object> runCpuProfile(int seconds, int top, boolean includeRaw) {
    if (cpuProfileRunning) throw new ApiException("已有 CPU 采样进行中，请稍后再试");
    cpuProfileRunning = true;
    Path dumpFile = null;
    try {
      long t0 = System.currentTimeMillis();
      try (Recording recording = new Recording()) {
        // 只开执行采样事件，周期 10ms（每秒约 100 个样本/线程，开销低）
        recording.enable("jdk.ExecutionSample").withPeriod(Duration.ofMillis(10));
        recording.start();
        Thread.sleep(seconds * 1000L);
        recording.stop();
        dumpFile = Files.createTempFile("qadmin_jfr_", ".jfr");
        recording.dump(dumpFile);
      }
      int totalMs = (int) (System.currentTimeMillis() - t0);

      // 按 栈顶方法(fn|loc) 聚合命中次数（栈顶=当前正在执行=自身耗时）
      Map<String, long[]> hits = new LinkedHashMap<>();
      Map<String, String[]> labels = new LinkedHashMap<>();
      long totalSamples = 0;
      try (RecordingFile file = new RecordingFile(dumpFile)) {
        while (file.hasMoreEvents()) {
          RecordedEvent event = file.readEvent();
          if (!"jdk.ExecutionSample".equals(event.getEventType().getName())) continue;
          RecordedStackTrace stack = event.getStackTrace();
          if (stack == null) continue;
          List<RecordedFrame> frames = stack.getFrames();
          if (frames.isEmpty()) continue;
          totalSamples++;
          RecordedFrame topFrame = frames.get(0);
          RecordedMethod method = topFrame.getMethod();
          String typeName = method.getType() != null ? method.getType().getName() : "";
          String fn = (typeName.isEmpty() ? "" : typeName + ".") + method.getName();
          int line = topFrame.getLineNumber();
          String loc = typeName.isEmpty() ? "" : (line > 0 ? typeName + ":" + line : typeName);
          String key = fn + "|" + loc;
          hits.computeIfAbsent(key, k -> { labels.put(k, new String[]{fn, loc}); return new long[]{0}; })[0]++;
        }
      }

      long denom = totalSamples > 0 ? totalSamples : 1;
      List<Map.Entry<String, long[]>> sorted = new ArrayList<>(hits.entrySet());
      sorted.sort((a, b) -> Long.compare(b.getValue()[0], a.getValue()[0]));
      List<Map<String, Object>> hot = new ArrayList<>();
      List<Map<String, Object>> raw = includeRaw ? new ArrayList<>() : null;
      int idx = 0;
      for (Map.Entry<String, long[]> entry : sorted) {
        long count = entry.getValue()[0];
        String[] lbl = labels.get(entry.getKey());
        if (idx < top) {
          Map<String, Object> item = new LinkedHashMap<>();
          item.put("pct", round1((double) count / denom * 100));
          item.put("ms", Math.round((double) count / denom * totalMs));
          item.put("fn", lbl[0]);
          item.put("loc", lbl[1]);
          hot.add(item);
        }
        if (includeRaw) {
          Map<String, Object> item = new LinkedHashMap<>();
          item.put("fn", lbl[0]);
          item.put("loc", lbl[1]);
          item.put("samples", count);
          item.put("ms", Math.round((double) count / denom * totalMs));
          raw.add(item);
        }
        idx++;
      }

      Map<String, Object> result = new LinkedHashMap<>();
      result.put("workerId", workerRegistry.getWorkerId());
      result.put("lang", "java");
      result.put("pid", workerRegistry.getPid());
      result.put("seconds", seconds);
      result.put("totalSamples", totalSamples);
      result.put("totalMs", totalMs);
      result.put("hot", hot);
      result.put("note", "pct=栈顶方法命中占比(JFR ExecutionSample 近似自身耗时,不含子调用)；多 worker 部署下本结果仅代表 workerId 这一个进程，重复请求可覆盖其他 worker");
      if (includeRaw) result.put("raw", raw);
      return result;
    } catch (InterruptedException e) {
      Thread.currentThread().interrupt();
      throw new ApiException("CPU 采样被中断");
    } catch (Exception e) {
      log.error("[diagnostics] CPU 采样失败", e);
      throw new ApiException("CPU 采样失败: " + e.getMessage());
    } finally {
      if (dumpFile != null) {
        try {
          Files.deleteIfExists(dumpFile);
        } catch (Exception e) {
          log.warn("[diagnostics] 删除 JFR 临时文件失败 {}", dumpFile, e);
        }
      }
      cpuProfileRunning = false;
    }
  }

  // ========== 实时运行指标（1 秒窗口实测）==========

  // cpuPercent 用 OperatingSystemMXBean.getProcessCpuTime 差分实测（不除核数，单核 100% 为满，与 WorkerSnapshotService 口径一致）
  public Map<String, Object> getRealtimeStats() {
    long cpuStartNs = osBean.getProcessCpuTime();
    long t0 = System.nanoTime();
    try {
      Thread.sleep(1000);
    } catch (InterruptedException e) {
      Thread.currentThread().interrupt();
    }
    long elapsedNs = System.nanoTime() - t0;
    long cpuEndNs = osBean.getProcessCpuTime();
    double cpuPercent = 0;
    if (elapsedNs > 0 && cpuStartNs >= 0 && cpuEndNs >= 0) {
      cpuPercent = (double) (cpuEndNs - cpuStartNs) / elapsedNs * 100;
    }
    if (cpuPercent < 0) cpuPercent = 0;

    var heap = ManagementFactory.getMemoryMXBean().getHeapMemoryUsage();
    var nonHeap = ManagementFactory.getMemoryMXBean().getNonHeapMemoryUsage();
    long rss = readProcessRssBytes();

    Map<String, Object> memory = new LinkedHashMap<>();
    memory.put("rss", rss);
    memory.put("heapUsed", heap.getUsed());
    memory.put("heapTotal", heap.getCommitted());
    memory.put("external", nonHeap.getUsed());

    Map<String, Object> result = new LinkedHashMap<>();
    result.put("workerId", workerRegistry.getWorkerId());
    result.put("lang", "java");
    result.put("pid", workerRegistry.getPid());
    result.put("uptimeSec", runtimeBean.getUptime() / 1000);
    // 进程真实 CPU 占用（单核 100% 为满）
    result.put("cpuPercent", round1(cpuPercent));
    // JVM 无事件循环：用 getProcessCpuLoad（全核归一 0-1）补充系统侧负载视角，对齐字段不缺位
    double sysLoad = osBean.getProcessCpuLoad();
    result.put("processCpuLoad", sysLoad < 0 ? 0 : round3(sysLoad));
    result.put("memory", memory);
    return result;
  }

  // /proc/self/status VmRSS（字节），非 Linux 取 0
  private long readProcessRssBytes() {
    try {
      for (String line : Files.readAllLines(Path.of("/proc/self/status"))) {
        if (line.startsWith("VmRSS:")) {
          String[] fields = line.split("\\s+");
          if (fields.length >= 2) return Long.parseLong(fields[1]) * 1024;
        }
      }
    } catch (Exception ignored) {
    }
    return 0;
  }

  // ========== Redis 慢日志 ==========

  // SLOWLOG GET count：返回 [{id,timestamp,durationUs,command}]；底层命令是外部边界，做防御性解析
  public List<Map<String, Object>> getRedisSlowLog(int count) {
    List<Map<String, Object>> result = new ArrayList<>();
    try (RedisConnection conn = redis.raw().getConnectionFactory().getConnection()) {
      Object raw = conn.execute("SLOWLOG",
          "GET".getBytes(StandardCharsets.UTF_8), String.valueOf(count).getBytes(StandardCharsets.UTF_8));
      if (!(raw instanceof List<?> entries)) return result;
      for (Object entryObj : entries) {
        if (!(entryObj instanceof List<?> entry) || entry.size() < 4) continue;
        Map<String, Object> item = new LinkedHashMap<>();
        item.put("id", toLong(entry.get(0)));
        item.put("timestamp", toLong(entry.get(1)));
        item.put("durationUs", toLong(entry.get(2)));
        Object cmdObj = entry.get(3);
        StringBuilder command = new StringBuilder();
        if (cmdObj instanceof List<?> parts) {
          for (Object part : parts) {
            if (command.length() > 0) command.append(' ');
            command.append(toStr(part));
          }
        } else {
          command.append(toStr(cmdObj));
        }
        item.put("command", command.toString());
        result.add(item);
      }
    } catch (Exception e) {
      log.warn("[diagnostics] Redis SLOWLOG 获取失败", e);
    }
    return result;
  }

  private long toLong(Object v) {
    if (v instanceof Number n) return n.longValue();
    try {
      return Long.parseLong(toStr(v));
    } catch (NumberFormatException e) {
      return 0;
    }
  }

  private String toStr(Object v) {
    if (v == null) return "";
    if (v instanceof byte[] b) return new String(b);
    return String.valueOf(v);
  }

  // ========== AI 诊断报告（一次拿全）==========

  public Map<String, Object> getAiReport() {
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("generatedAt", Instant.now().toString());
    result.put("realtime", getRealtimeStats());
    result.put("metrics", workerSnapshot.getWorkerMetricSnapshot());
    // server_java 无慢 SQL 收集器（NestJS 专属），槽位置空保持结构对齐
    result.put("slowQueries", new ArrayList<>());
    result.put("redisSlowLog", getRedisSlowLog(20));
    result.put("hint", "cpuPercent/processCpuLoad 异常时，用 cpu-profile?seconds=10 采样定位方法级热点");
    return result;
  }

  // ========== AI 诊断 Key（存 sys_config）==========

  public String getDiagKey() {
    Config row = findConfig();
    return row != null && row.getConfigValue() != null && !row.getConfigValue().isEmpty() ? row.getConfigValue() : null;
  }

  public String regenerateDiagKey() {
    String key = "diag_" + randomHex(24);
    LocalDateTime now = LocalDateTime.now(ZoneOffset.UTC);
    Config existing = findConfig();
    if (existing != null) {
      existing.setConfigValue(key);
      existing.setUpdateTime(now);
      configMapper.updateById(existing);
    } else {
      Config config = new Config();
      config.setConfigName("AI 诊断接口访问 Key");
      config.setConfigKey(DIAG_KEY_CONFIG);
      config.setConfigValue(key);
      config.setConfigType("N");
      config.setRemark("持有者可免登录访问 /monitor/diag/*");
      config.setCreateTime(now);
      config.setUpdateTime(now);
      configMapper.insert(config);
    }
    log.info("[diagnostics] AI 诊断 Key 已{}", existing != null ? "重置" : "生成");
    return key;
  }

  // 公开通道鉴权：env 关闭 → 404（对外不暴露端点存在）；key 缺失/不符 → 401
  public void assertDiagKey(String key) {
    if (!props.isMonDiagPublicEnabled()) throw new ApiException("Not Found", 404);
    String expected = getDiagKey();
    if (expected == null || key == null || !key.equals(expected)) throw new ApiException("诊断 Key 无效或未配置", 401);
  }

  private Config findConfig() {
    QueryWrapper<Config> qw = new QueryWrapper<>();
    qw.eq("config_key", DIAG_KEY_CONFIG).last("LIMIT 1");
    return configMapper.selectOne(qw);
  }

  private String randomHex(int bytes) {
    byte[] buf = new byte[bytes];
    RANDOM.nextBytes(buf);
    StringBuilder sb = new StringBuilder(bytes * 2);
    for (byte b : buf) sb.append(String.format("%02x", b));
    return sb.toString();
  }

  private double round1(double v) {
    return Math.round(v * 10) / 10.0;
  }

  private double round3(double v) {
    return Math.round(v * 1000) / 1000.0;
  }
}
