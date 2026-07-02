package com.qadmin.modules.monitor;

import java.net.InetAddress;
import java.time.Instant;
import java.time.ZoneOffset;
import java.time.format.DateTimeFormatter;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import jakarta.annotation.PostConstruct;
import jakarta.annotation.PreDestroy;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Service;

// 把本进程注册为 worker 到共享 hash qadmin:workers（与 Go/Rust 同 key，供监控页跨语言聚合）
// workerId=<pid>_java，lang=java，value JSON {lang,pid,hostname,startedAt,lastHeartbeat}（RFC3339 UTC）
// 心跳 qadmin:worker:<id>:heartbeat="1" EX30 每 10s 刷；关停 HDEL + 删快照
@Service
public class WorkerRegistryService {

  private static final Logger log = LoggerFactory.getLogger(WorkerRegistryService.class);
  // Go time.RFC3339 无小数秒：2026-06-14T03:00:00Z
  private static final DateTimeFormatter RFC3339 =
      DateTimeFormatter.ofPattern("yyyy-MM-dd'T'HH:mm:ss'Z'").withZone(ZoneOffset.UTC);

  private final RedisService redis;
  private final ObjectMapper mapper;

  private final String workerId;
  private final long pid;
  private final String hostname;
  private final String startedAt;

  public WorkerRegistryService(RedisService redis, ObjectMapper mapper) {
    this.redis = redis;
    this.mapper = mapper;
    this.pid = ProcessHandle.current().pid();
    this.hostname = resolveHostname();
    this.workerId = "java_" + hostname + "_" + pid;
    this.startedAt = RFC3339.format(Instant.now());
  }

  private static String resolveHostname() {
    String h = System.getenv("HOSTNAME");
    if (h == null || h.isBlank()) h = System.getenv("COMPUTERNAME");
    if (h == null || h.isBlank()) {
      try {
        h = InetAddress.getLocalHost().getHostName();
      } catch (Exception e) {
        h = "unknown";
      }
    }
    return h;
  }

  public String getWorkerId() { return workerId; }
  public long getPid() { return pid; }
  public String getHostname() { return hostname; }
  public String getStartedAt() { return startedAt; }

  @PostConstruct
  public void register() {
    writeInfo();
    redis.setEx(SysRedisKeys.workerHeartbeat(workerId), "1", SysRedisKeys.TTL_HEARTBEAT);
    log.info("[worker] 注册完成 workerId={}", workerId);
  }

  // 每 10s 刷心跳 + 更新 lastHeartbeat
  @Scheduled(fixedRate = 10000)
  public void heartbeat() {
    redis.setEx(SysRedisKeys.workerHeartbeat(workerId), "1", SysRedisKeys.TTL_HEARTBEAT);
    writeInfo();
  }

  private void writeInfo() {
    Map<String, Object> info = new LinkedHashMap<>();
    info.put("lang", "java");
    info.put("pid", pid);
    info.put("hostname", hostname);
    info.put("startedAt", startedAt);
    info.put("lastHeartbeat", RFC3339.format(Instant.now()));
    try {
      redis.hSet(SysRedisKeys.WORKERS, workerId, mapper.writeValueAsString(info));
    } catch (Exception e) {
      log.warn("[worker] 写注册信息失败 workerId={}", workerId, e);
    }
  }

  @PreDestroy
  public void deregister() {
    redis.hDel(SysRedisKeys.WORKERS, workerId);
    redis.delete(SysRedisKeys.workerHeartbeat(workerId));
    redis.delete(SysRedisKeys.workerSnapshot(workerId, "trends"));
    redis.delete(SysRedisKeys.workerSnapshot(workerId, "process"));
    redis.delete(SysRedisKeys.workerSnapshot(workerId, "slots"));
    log.info("[worker] 注销完成 workerId={}", workerId);
  }

  // 读 qadmin:workers hash，每 field 用 heartbeat key EXISTS 判在线；缺失则惰性 HDEL + 删快照
  // 返回字段对齐 Go WorkerInfoEntry：id/lang/pid/hostname/startedAt/lastHeartbeat/isOnline
  public List<Map<String, Object>> getWorkerList() {
    Map<Object, Object> all = redis.hGetAll(SysRedisKeys.WORKERS);
    List<Map<String, Object>> result = new ArrayList<>();
    if (all == null) return result;
    for (Map.Entry<Object, Object> e : all.entrySet()) {
      String wid = String.valueOf(e.getKey());
      // 心跳过期：惰性清理索引与快照
      if (!Boolean.TRUE.equals(redis.hasKey(SysRedisKeys.workerHeartbeat(wid)))) {
        redis.hDel(SysRedisKeys.WORKERS, wid);
        redis.delete(SysRedisKeys.workerSnapshot(wid, "trends"));
        redis.delete(SysRedisKeys.workerSnapshot(wid, "process"));
        redis.delete(SysRedisKeys.workerSnapshot(wid, "slots"));
        continue;
      }
      try {
        Map<String, Object> info = mapper.readValue(String.valueOf(e.getValue()), Map.class);
        Map<String, Object> item = new LinkedHashMap<>();
        item.put("id", wid);
        item.put("lang", info.get("lang"));
        item.put("pid", info.get("pid"));
        item.put("hostname", info.get("hostname"));
        item.put("startedAt", info.get("startedAt"));
        item.put("lastHeartbeat", info.get("lastHeartbeat"));
        item.put("isOnline", true);
        result.add(item);
      } catch (Exception ex) {
        log.warn("[worker] 解析注册信息失败 workerId={}", wid, ex);
      }
    }
    return result;
  }
}
