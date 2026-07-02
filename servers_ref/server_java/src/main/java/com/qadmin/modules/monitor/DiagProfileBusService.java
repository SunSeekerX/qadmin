package com.qadmin.modules.monitor;

import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import jakarta.annotation.PostConstruct;
import jakarta.annotation.PreDestroy;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.data.redis.connection.Message;
import org.springframework.data.redis.connection.MessageListener;
import org.springframework.data.redis.listener.ChannelTopic;
import org.springframework.data.redis.listener.RedisMessageListenerContainer;
import org.springframework.stereotype.Service;

// CPU 采样跨 worker 指令总线（对齐 NestJS MonDiagProfileBusService / server_py mon_diag_profile_bus）
// 启动订阅 qadmin:diag:profile:cmd，收到指令(targets 含本 WORKER_ID)就本地采样并把结果写 result key（TTL 兜底）
// 发起方(cpu-profile 带 worker 参数)发布指令后轮询 result key 取回；不带 worker 则直接采本进程
// 与 config:refresh 不同(那是单向广播无回包)，这里是请求-应答(result key + 轮询)，故独立起 MessageListenerContainer 订阅
@Service
public class DiagProfileBusService implements MessageListener {

  private static final Logger log = LoggerFactory.getLogger(DiagProfileBusService.class);
  private static final SecureRandom RANDOM = new SecureRandom();
  // 支持 CPU 采样的语言（java 用 JFR / nestjs 用 V8 inspector / python cProfile / go pprof / rust）；其余 worker 返回"暂不支持"
  private static final Set<String> PROFILEABLE_LANGS = Set.of("java", "python", "nestjs", "go", "rust");

  private final RedisService redis;
  private final ObjectMapper mapper;
  private final DiagnosticsService diagnostics;
  private final WorkerRegistryService workerRegistry;

  private RedisMessageListenerContainer container;

  public DiagProfileBusService(RedisService redis, ObjectMapper mapper,
                               DiagnosticsService diagnostics, WorkerRegistryService workerRegistry) {
    this.redis = redis;
    this.mapper = mapper;
    this.diagnostics = diagnostics;
    this.workerRegistry = workerRegistry;
  }

  // 起一个独立监听容器订阅 cmd channel（复用 StringRedisTemplate 的连接工厂）
  @PostConstruct
  public void subscribe() {
    container = new RedisMessageListenerContainer();
    container.setConnectionFactory(redis.raw().getRequiredConnectionFactory());
    container.afterPropertiesSet();
    container.start();
    container.addMessageListener(this, new ChannelTopic(SysRedisKeys.DIAG_PROFILE_CMD_CHANNEL));
    log.info("[diagnostics] CPU 采样指令总线已订阅");
  }

  @PreDestroy
  public void unsubscribe() {
    if (container == null) return;
    try {
      container.stop();
      container.destroy();
    } catch (Exception e) {
      log.warn("[diagnostics] 采样总线关闭失败", e);
    }
    container = null;
  }

  // 收到 cmd channel 消息：异常打全堆栈不冒泡到监听线程
  @Override
  public void onMessage(Message message, byte[] pattern) {
    try {
      handleCommand(new String(message.getBody()));
    } catch (Exception e) {
      log.error("[diagnostics] 处理采样指令失败", e);
    }
  }

  // 处理一条采样指令：仅当 targets 含本 worker 才采样，采完写 result key
  @SuppressWarnings("unchecked")
  private void handleCommand(String body) throws Exception {
    Map<String, Object> cmd = mapper.readValue(body, Map.class);
    Object targetsObj = cmd.get("targets");
    if (!(targetsObj instanceof List<?> targets) || !targets.contains(workerRegistry.getWorkerId())) return;
    int seconds = clamp(cmd.get("seconds"), 10, 1, 60);
    int top = clamp(cmd.get("top"), 30, 1, 200);
    boolean raw = Boolean.TRUE.equals(cmd.get("raw"));
    String requestId = String.valueOf(cmd.get("requestId"));
    Map<String, Object> result = profileLocalSafe(seconds, top, raw);
    try {
      redis.setEx(SysRedisKeys.diagProfileResult(requestId, workerRegistry.getWorkerId()),
          mapper.writeValueAsString(result), SysRedisKeys.TTL_DIAG_PROFILE_RESULT);
    } catch (Exception e) {
      log.warn("[diagnostics] 采样结果写回失败 requestId={}", requestId, e);
    }
  }

  // 本地安全采样：异常不抛出，包成错误结构返回（写回 result 供发起方感知）
  private Map<String, Object> profileLocalSafe(int seconds, int top, boolean raw) {
    try {
      return diagnostics.runCpuProfile(seconds, top, raw);
    } catch (Exception e) {
      log.error("[diagnostics] 本地采样失败", e);
      Map<String, Object> err = new LinkedHashMap<>();
      err.put("workerId", workerRegistry.getWorkerId());
      err.put("lang", "java");
      err.put("pid", workerRegistry.getPid());
      err.put("error", e.getMessage() != null ? e.getMessage() : "采样失败");
      return err;
    }
  }

  // 在线 worker 列表（供采样目标选择）
  public List<Map<String, Object>> listWorkers() {
    return workerRegistry.getWorkerList();
  }

  // 派发采样：无 target 采本进程；target=all 广播全部可采 worker；指定单个则总线点对点
  public Object dispatch(String target, int seconds, int top, boolean raw) {
    if (target == null || target.isEmpty()) return diagnostics.runCpuProfile(seconds, top, raw);

    List<Map<String, Object>> workers = workerRegistry.getWorkerList();

    if ("all".equals(target)) {
      List<Map<String, Object>> profileable = new ArrayList<>();
      for (Map<String, Object> w : workers) {
        if (PROFILEABLE_LANGS.contains(String.valueOf(w.get("lang")))) profileable.add(w);
      }
      String requestId = workerRegistry.getWorkerId() + "_" + randomHex(8);
      if (!profileable.isEmpty()) {
        List<String> ids = new ArrayList<>();
        for (Map<String, Object> w : profileable) ids.add(String.valueOf(w.get("id")));
        publishCommand(requestId, ids, seconds, top, raw);
      }
      List<Object> results = new ArrayList<>();
      for (Map<String, Object> w : workers) {
        String wid = String.valueOf(w.get("id"));
        String lang = String.valueOf(w.get("lang"));
        if (PROFILEABLE_LANGS.contains(lang)) {
          results.add(awaitResult(requestId, wid, seconds));
        } else {
          Map<String, Object> item = new LinkedHashMap<>();
          item.put("workerId", wid);
          item.put("lang", lang);
          item.put("error", lang + " 暂不支持采样");
          results.add(item);
        }
      }
      Map<String, Object> wrap = new LinkedHashMap<>();
      wrap.put("results", results);
      return wrap;
    }

    Map<String, Object> targetWorker = null;
    for (Map<String, Object> w : workers) {
      if (target.equals(String.valueOf(w.get("id")))) { targetWorker = w; break; }
    }
    if (targetWorker == null) {
      Map<String, Object> err = new LinkedHashMap<>();
      err.put("workerId", target);
      err.put("error", "worker 不在线");
      return err;
    }
    String lang = String.valueOf(targetWorker.get("lang"));
    if (!PROFILEABLE_LANGS.contains(lang)) {
      Map<String, Object> err = new LinkedHashMap<>();
      err.put("workerId", target);
      err.put("lang", lang);
      err.put("error", lang + " 暂不支持采样");
      return err;
    }
    String requestId = workerRegistry.getWorkerId() + "_" + randomHex(8);
    publishCommand(requestId, List.of(target), seconds, top, raw);
    return awaitResult(requestId, target, seconds);
  }

  // 发布采样指令（载荷字段与 NestJS/py 逐字一致）
  private void publishCommand(String requestId, List<String> targets, int seconds, int top, boolean raw) {
    Map<String, Object> cmd = new LinkedHashMap<>();
    cmd.put("requestId", requestId);
    cmd.put("targets", targets);
    cmd.put("seconds", seconds);
    cmd.put("top", top);
    cmd.put("raw", raw);
    cmd.put("wid", workerRegistry.getWorkerId());
    try {
      redis.publish(SysRedisKeys.DIAG_PROFILE_CMD_CHANNEL, mapper.writeValueAsString(cmd));
    } catch (Exception e) {
      log.warn("[diagnostics] 发布采样指令失败 requestId={}", requestId, e);
    }
  }

  // 轮询取回某 worker 的采样结果（取到即删；超时返回未响应）
  private Object awaitResult(String requestId, String workerId, int seconds) {
    String key = SysRedisKeys.diagProfileResult(requestId, workerId);
    long deadline = System.currentTimeMillis() + seconds * 1000L + 10000L;
    while (System.currentTimeMillis() < deadline) {
      String json = redis.get(key);
      if (json != null) {
        redis.delete(key);
        try {
          return mapper.readValue(json, Map.class);
        } catch (Exception e) {
          log.warn("[diagnostics] 解析采样结果失败 requestId={} workerId={}", requestId, workerId, e);
          break;
        }
      }
      try {
        Thread.sleep(250);
      } catch (InterruptedException e) {
        Thread.currentThread().interrupt();
        break;
      }
    }
    Map<String, Object> err = new LinkedHashMap<>();
    err.put("workerId", workerId);
    err.put("error", "worker 未响应（可能离线、繁忙或不支持采样）");
    return err;
  }

  // 解析数值入参并夹取范围
  private int clamp(Object v, int def, int min, int max) {
    int n = def;
    if (v instanceof Number num) {
      n = num.intValue();
    } else if (v != null) {
      try {
        n = Integer.parseInt(String.valueOf(v));
      } catch (NumberFormatException ignored) {
      }
    }
    return Math.min(max, Math.max(min, n));
  }

  private String randomHex(int bytes) {
    byte[] buf = new byte[bytes];
    RANDOM.nextBytes(buf);
    StringBuilder sb = new StringBuilder(bytes * 2);
    for (byte b : buf) sb.append(String.format("%02x", b));
    return sb.toString();
  }
}
