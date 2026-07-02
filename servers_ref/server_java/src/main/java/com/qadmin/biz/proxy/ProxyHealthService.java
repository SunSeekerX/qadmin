package com.qadmin.biz.proxy;

import java.io.IOException;
import java.net.InetSocketAddress;
import java.net.PasswordAuthentication;
import java.net.Proxy;
import java.net.URI;
import java.time.Duration;
import java.time.Instant;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.biz.proxy.entity.ProxyPool;
import com.qadmin.biz.proxy.mapper.ProxyPoolMapper;
import com.qadmin.common.ApiException;
import com.qadmin.shared.DistributedLock;
import com.qadmin.shared.RedisService;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Service;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;

// 代理健康检查服务（对齐 NestJS proxy_health.service.ts + Go proxy_health_service.go）
// 实际对代理发起探测请求（走代理连 google 测可达/延迟），失败累加 healthCheckFailures、置 isHealthy
// 健康历史写 Redis List qadmin:proxy:health_history:{id}（≤50 条 7天TTL）
// 定时全量检查走分布式锁 leader（每 2 分钟），与 NestJS @Cron('0 */2 * * * *') 同频
@Service
public class ProxyHealthService {

  private static final Logger log = LoggerFactory.getLogger(ProxyHealthService.class);

  private static final String HEALTH_CHECK_URL = "https://www.google.com";
  private static final int HEALTH_CHECK_TIMEOUT_MS = 10_000;
  private static final int CONCURRENCY = 10;

  private final ProxyPoolService poolService;
  private final ProxyPoolMapper proxyMapper;
  private final RedisService redis;
  private final DistributedLock lock;
  private final ObjectMapper mapper;

  public ProxyHealthService(ProxyPoolService poolService, ProxyPoolMapper proxyMapper,
                            RedisService redis, DistributedLock lock, ObjectMapper mapper) {
    this.poolService = poolService;
    this.proxyMapper = proxyMapper;
    this.redis = redis;
    this.lock = lock;
    this.mapper = mapper;
  }

  // ========== 探测核心 ==========

  // 经代理发起 HEAD 探测：返回 { healthy, latencyMs, statusCode?, error?, request }
  // Java HttpURLConnection 支持 HTTP/SOCKS Proxy；socks5+tls 无原生支持，按普通 socks5 尽力探测
  public Map<String, Object> probe(String proxyUrl) {
    long start = System.currentTimeMillis();
    Map<String, Object> requestCtx = new LinkedHashMap<>();
    requestCtx.put("url", HEALTH_CHECK_URL);
    requestCtx.put("method", "HEAD");
    requestCtx.put("proxy", maskUrl(proxyUrl));

    java.net.HttpURLConnection conn = null;
    try {
      Proxy proxy = buildProxy(proxyUrl);
      URI target = URI.create(HEALTH_CHECK_URL);
      conn = (java.net.HttpURLConnection) target.toURL().openConnection(proxy);
      conn.setRequestMethod("HEAD");
      conn.setConnectTimeout(HEALTH_CHECK_TIMEOUT_MS);
      conn.setReadTimeout(HEALTH_CHECK_TIMEOUT_MS);
      conn.setInstanceFollowRedirects(false);
      int code = conn.getResponseCode();
      long latency = System.currentTimeMillis() - start;
      boolean healthy = code >= 200 && code < 400;
      Map<String, Object> result = new LinkedHashMap<>();
      result.put("healthy", healthy);
      result.put("latencyMs", latency);
      result.put("statusCode", code);
      result.put("request", requestCtx);
      return result;
    } catch (Exception e) {
      long latency = System.currentTimeMillis() - start;
      log.warn("[proxy] 健康检查失败 proxy={} [{}ms]: {}", maskUrl(proxyUrl), latency, e.getMessage());
      Map<String, Object> result = new LinkedHashMap<>();
      result.put("healthy", false);
      result.put("latencyMs", latency);
      result.put("error", e.getMessage());
      result.put("request", requestCtx);
      return result;
    } finally {
      if (conn != null) conn.disconnect();
    }
  }

  // 构建 Proxy 对象：http(s)→HTTP 代理，socks5/socks5h/socks5+tls→SOCKS 代理；带凭据时设全局 Authenticator
  private Proxy buildProxy(String proxyUrl) {
    URI u = URI.create(proxyUrl);
    String scheme = u.getScheme() == null ? "" : u.getScheme().toLowerCase();
    String host = u.getHost();
    int port = u.getPort();
    if (u.getUserInfo() != null) {
      String[] parts = u.getUserInfo().split(":", 2);
      String user = parts[0];
      String pass = parts.length > 1 ? parts[1] : "";
      // JDK 全局 Authenticator（HTTP 代理用）；SOCKS 凭据 JDK 通过 java.net.socks.username/password 读不到 per-conn，尽力
      java.net.Authenticator.setDefault(new java.net.Authenticator() {
        @Override
        protected PasswordAuthentication getPasswordAuthentication() {
          return new PasswordAuthentication(user, pass.toCharArray());
        }
      });
    }
    if (scheme.startsWith("socks")) {
      return new Proxy(Proxy.Type.SOCKS, new InetSocketAddress(host, port));
    }
    return new Proxy(Proxy.Type.HTTP, new InetSocketAddress(host, port));
  }

  private String maskUrl(String url) {
    return com.qadmin.biz.proxy.core.ProxyPoolCore.maskProxyUrl(url);
  }

  // ========== 单个/全量健康检查 ==========

  public Map<String, Object> checkProxyById(Integer proxyId) {
    ProxyPool proxy = proxyMapper.selectById(proxyId);
    if (proxy == null) throw new ApiException("代理 " + proxyId + " 不存在");
    Map<String, Object> result = probe(proxy.getUrl());
    boolean healthy = Boolean.TRUE.equals(result.get("healthy"));
    poolService.onHealthChanged(proxyId, healthy);
    recordHealthCheck(proxyId, result);
    return result;
  }

  // 手动触发全量健康检查（分布式锁防重复执行），返回是否成功启动
  public boolean tryManualCheckAll() {
    String token = lock.tryAcquire(ProxyPoolKeys.HEALTH_CHECK_LOCK, 60_000L);
    if (token == null) return false;
    try {
      checkAllProxies();
      return true;
    } finally {
      lock.release(ProxyPoolKeys.HEALTH_CHECK_LOCK, token);
    }
  }

  // 定时全量健康检查：每 2 分钟，分布式锁 leader（对齐 NestJS @Cron('0 */2 * * * *')）
  @Scheduled(cron = "0 */2 * * * *")
  public void cronCheckAllProxies() {
    Map<String, Object> cfg = poolService.getHealthCheckConfig();
    if (!Boolean.TRUE.equals(cfg.get("cronEnabled"))) return;
    String token = lock.tryAcquire(ProxyPoolKeys.HEALTH_CHECK_LOCK, 120_000L);
    if (token == null) return;
    try {
      checkAllProxies();
    } catch (Exception e) {
      log.error("[proxy] 定时健康检查失败", e);
    } finally {
      lock.release(ProxyPoolKeys.HEALTH_CHECK_LOCK, token);
    }
  }

  // 检查所有启用代理（并发探测）
  public void checkAllProxies() {
    List<ProxyPool> proxies = proxyMapper.selectList(new QueryWrapper<ProxyPool>().eq("status", 1));
    if (proxies.isEmpty()) return;
    log.info("[proxy] 开始健康检查，共 {} 个代理", proxies.size());
    ExecutorService pool = Executors.newFixedThreadPool(Math.min(CONCURRENCY, proxies.size()));
    try {
      List<Future<?>> futures = new ArrayList<>();
      for (ProxyPool proxy : proxies) {
        futures.add(pool.submit(() -> {
          Map<String, Object> result = probe(proxy.getUrl());
          boolean healthy = Boolean.TRUE.equals(result.get("healthy"));
          poolService.onHealthChanged(proxy.getId(), healthy);
          try {
            recordHealthCheck(proxy.getId(), result);
          } catch (Exception e) {
            log.error("[proxy] 记录健康检查历史失败 id={}", proxy.getId(), e);
          }
        }));
      }
      for (Future<?> f : futures) {
        try { f.get(); } catch (Exception e) { log.error("[proxy] 健康检查任务异常", e); }
      }
    } finally {
      pool.shutdown();
      try { pool.awaitTermination(60, TimeUnit.SECONDS); } catch (InterruptedException e) { Thread.currentThread().interrupt(); }
    }
    log.info("[proxy] 健康检查完成");
  }

  // 批量检查代理 URL（不需先创建），并发探测，返回 [{ url, healthy, latencyMs, error? }]
  public List<Map<String, Object>> checkProxyUrls(List<String> urls) {
    List<Map<String, Object>> results = new ArrayList<>();
    if (urls == null || urls.isEmpty()) return results;
    ExecutorService pool = Executors.newFixedThreadPool(Math.min(CONCURRENCY, urls.size()));
    try {
      List<Future<Map<String, Object>>> futures = new ArrayList<>();
      for (String url : urls) {
        futures.add(pool.submit(() -> {
          Map<String, Object> probe = probe(url);
          Map<String, Object> item = new LinkedHashMap<>();
          item.put("url", url);
          item.put("healthy", probe.get("healthy"));
          item.put("latencyMs", probe.get("latencyMs"));
          if (probe.get("error") != null) item.put("error", probe.get("error"));
          return item;
        }));
      }
      for (Future<Map<String, Object>> f : futures) {
        try { results.add(f.get()); } catch (Exception e) {
          log.error("[proxy] 批量检查任务异常", e);
        }
      }
    } finally {
      pool.shutdown();
    }
    return results;
  }

  // ========== 质量检测 ==========
  // 经代理跑基础连通性（取出口 IP）+ 上游可达性（openai/anthropic/gemini/codex），评分 A-F，不持久化
  public Map<String, Object> checkProxyQuality(Integer proxyId) {
    ProxyPool proxy = proxyMapper.selectById(proxyId);
    if (proxy == null) throw new ApiException("代理 " + proxyId + " 不存在");
    log.info("[proxy] 开始质量检测: 代理 {} ({})", proxyId, proxy.getName());

    List<Map<String, Object>> items = new ArrayList<>();
    String[] exitIp = {""};
    String[] exitRegion = {""};
    long[] baseLatency = {0};

    // 1. 基础连通性（取出口 IP）
    Map<String, Object> baseItem = qualityTarget("base_connectivity", () -> {
      long start = System.currentTimeMillis();
      HttpGetResult r = getViaProxy(proxy.getUrl(), "http://ip-api.com/json/?fields=query,country,regionName", 8_000);
      long latency = System.currentTimeMillis() - start;
      if (r.status == 200 && r.body != null) {
        try {
          Map<?, ?> data = mapper.readValue(r.body, Map.class);
          Object q = data.get("query");
          if (q != null) {
            exitIp[0] = String.valueOf(q);
            String country = data.get("country") == null ? "" : String.valueOf(data.get("country"));
            String region = data.get("regionName") == null ? "" : String.valueOf(data.get("regionName"));
            exitRegion[0] = (country + (region.isEmpty() ? "" : " / " + region)).trim();
            baseLatency[0] = latency;
            return item("pass", 200, latency, "出口 IP: " + exitIp[0]);
          }
        } catch (Exception ignore) {}
      }
      return item("fail", r.status, latency, "无法获取出口 IP");
    });
    items.add(baseItem);

    // 2-5. 上游检测
    items.add(qualityTarget("openai", () -> {
      long start = System.currentTimeMillis();
      HttpGetResult r = getViaProxy(proxy.getUrl(), "https://api.openai.com/v1/models", HEALTH_CHECK_TIMEOUT_MS);
      return judgeUpstream(r.status, System.currentTimeMillis() - start, List.of(200, 401));
    }));
    items.add(qualityTarget("anthropic", () -> {
      long start = System.currentTimeMillis();
      HttpGetResult r = getViaProxy(proxy.getUrl(), "https://api.anthropic.com/v1/messages", HEALTH_CHECK_TIMEOUT_MS);
      return judgeUpstream(r.status, System.currentTimeMillis() - start, List.of(401, 405, 400));
    }));
    items.add(qualityTarget("gemini", () -> {
      long start = System.currentTimeMillis();
      HttpGetResult r = getViaProxy(proxy.getUrl(), "https://generativelanguage.googleapis.com/$discovery/rest", HEALTH_CHECK_TIMEOUT_MS);
      return judgeUpstream(r.status, System.currentTimeMillis() - start, List.of(200));
    }));
    items.add(qualityTarget("codex", () -> {
      long start = System.currentTimeMillis();
      HttpGetResult r = getViaProxy(proxy.getUrl(), "https://codex.openai.com/v1/responses", HEALTH_CHECK_TIMEOUT_MS);
      return judgeUpstream(r.status, System.currentTimeMillis() - start, List.of(401));
    }));

    // 评分
    int score = 100;
    int pass = 0, warn = 0, fail = 0;
    for (Map<String, Object> item : items) {
      String st = (String) item.get("status");
      if ("warn".equals(st)) { score -= 10; warn++; }
      else if ("fail".equals(st)) { score -= 22; fail++; }
      else pass++;
    }
    score = Math.max(0, score);
    String grade = score >= 90 ? "A" : score >= 75 ? "B" : score >= 60 ? "C" : score >= 40 ? "D" : "F";

    // 质量检测各项进 ClickHouse ring buffer（ctx=quality_<target>，只有 pass 算成功），对齐 NestJS 质量检测 recordResult
    for (Map<String, Object> item : items) {
      String target = String.valueOf(item.get("target"));
      boolean success = "pass".equals(item.get("status"));
      long latency = item.get("latencyMs") instanceof Number n ? n.longValue() : 0L;
      Integer httpStatus = item.get("httpStatus") instanceof Number s ? s.intValue() : null;
      String errorType = success ? null : com.qadmin.biz.proxy.core.ProxyPoolCore.classifyProxyErrorFromStatus(httpStatus);
      poolService.recordRequestLog(proxyId, "quality_" + target, success, latency, errorType);
    }

    Map<String, Object> result = new LinkedHashMap<>();
    result.put("proxyId", proxyId);
    result.put("score", score);
    result.put("grade", grade);
    result.put("summary", "通过 " + pass + " 项，告警 " + warn + " 项，失败 " + fail + " 项");
    result.put("exitIp", exitIp[0]);
    result.put("exitRegion", exitRegion[0]);
    result.put("baseLatencyMs", baseLatency[0]);
    result.put("checkedAt", System.currentTimeMillis());
    result.put("items", items);
    log.info("[proxy] 质量检测完成 {}: {}({}分)", proxy.getName(), grade, score);
    return result;
  }

  private interface QualitySupplier { Map<String, Object> get() throws Exception; }

  private Map<String, Object> qualityTarget(String target, QualitySupplier fn) {
    long start = System.currentTimeMillis();
    try {
      Map<String, Object> r = fn.get();
      r.put("target", target);
      return r;
    } catch (Exception e) {
      log.warn("[proxy] 质量检测项 {} 失败: {}", target, e.getMessage());
      Map<String, Object> r = item("fail", null, System.currentTimeMillis() - start,
          e.getMessage() == null ? "请求失败" : e.getMessage());
      r.put("target", target);
      return r;
    }
  }

  private Map<String, Object> judgeUpstream(int httpStatus, long latencyMs, List<Integer> allowed) {
    if (httpStatus == 403) return item("fail", httpStatus, latencyMs, "IP 被封禁");
    if (httpStatus == 429) return item("warn", httpStatus, latencyMs, "被限流 (429)");
    if (allowed.contains(httpStatus)) {
      boolean ok = httpStatus >= 200 && httpStatus < 300;
      return item(ok ? "pass" : "warn", httpStatus, latencyMs, ok ? "正常" : "可达 (" + httpStatus + ")");
    }
    return item("fail", httpStatus, latencyMs, "非预期状态码 " + httpStatus);
  }

  private Map<String, Object> item(String status, Integer httpStatus, long latencyMs, String message) {
    Map<String, Object> m = new LinkedHashMap<>();
    m.put("status", status);
    if (httpStatus != null) m.put("httpStatus", httpStatus);
    m.put("latencyMs", latencyMs);
    m.put("message", message);
    return m;
  }

  // 经代理 GET（读响应体，质量检测用）
  private HttpGetResult getViaProxy(String proxyUrl, String targetUrl, int timeoutMs) throws IOException {
    java.net.HttpURLConnection conn = null;
    try {
      Proxy proxy = buildProxy(proxyUrl);
      conn = (java.net.HttpURLConnection) URI.create(targetUrl).toURL().openConnection(proxy);
      conn.setRequestMethod("GET");
      conn.setConnectTimeout(timeoutMs);
      conn.setReadTimeout(timeoutMs);
      conn.setInstanceFollowRedirects(true);
      int code = conn.getResponseCode();
      String body = null;
      try (java.io.InputStream is = (code >= 200 && code < 400) ? conn.getInputStream() : conn.getErrorStream()) {
        if (is != null) body = new String(is.readAllBytes(), java.nio.charset.StandardCharsets.UTF_8);
      } catch (Exception ignore) {}
      return new HttpGetResult(code, body);
    } finally {
      if (conn != null) conn.disconnect();
    }
  }

  private static final class HttpGetResult {
    final int status;
    final String body;
    HttpGetResult(int status, String body) { this.status = status; this.body = body; }
  }

  // ========== 健康检查历史（Redis List）==========

  public void recordHealthCheck(Integer proxyId, Map<String, Object> result) {
    boolean healthy = Boolean.TRUE.equals(result.get("healthy"));
    long latencyMs = result.get("latencyMs") instanceof Number n ? n.longValue() : 0L;
    // 请求级明细进 ClickHouse ring buffer（ctx=health_check），供 dashboard/latency-trend 有本端数据
    // 对齐 NestJS proxy_health.service 探测后 recordResult(proxyId,'health_check',...) → requestLogRing
    Integer statusCode = result.get("statusCode") instanceof Number s ? s.intValue() : null;
    String errorType = healthy ? null : com.qadmin.biz.proxy.core.ProxyPoolCore.classifyProxyErrorFromStatus(statusCode);
    poolService.recordRequestLog(proxyId, "health_check", healthy, latencyMs, errorType);

    String key = ProxyPoolKeys.healthHistory(proxyId);
    Map<String, Object> entry = new LinkedHashMap<>();
    entry.put("time", Instant.now().toString());
    entry.put("healthy", result.get("healthy"));
    entry.put("latencyMs", result.get("latencyMs"));
    if (result.get("statusCode") != null) entry.put("statusCode", result.get("statusCode"));
    if (result.get("error") != null) entry.put("error", result.get("error"));
    if (result.get("request") != null) entry.put("request", result.get("request"));
    try {
      String json = mapper.writeValueAsString(entry);
      redis.lPush(key, json);
      redis.lTrim(key, 0, ProxyPoolKeys.HEALTH_HISTORY_MAX - 1);
      redis.expire(key, Duration.ofSeconds(ProxyPoolKeys.HEALTH_HISTORY_TTL_SEC));
    } catch (Exception e) {
      log.error("[proxy] 写健康历史失败 id={}", proxyId, e);
    }
  }

  public List<Map<String, Object>> getHealthHistory(Integer proxyId) {
    List<String> list = redis.lRange(ProxyPoolKeys.healthHistory(proxyId), 0, -1);
    List<Map<String, Object>> result = new ArrayList<>();
    if (list == null) return result;
    for (String item : list) {
      try {
        @SuppressWarnings("unchecked")
        Map<String, Object> m = mapper.readValue(item, Map.class);
        if (m.get("time") != null) result.add(m);
      } catch (Exception e) {
        log.error("[proxy] 解析健康历史失败", e);
      }
    }
    return result;
  }

  public void clearHealthHistory(Integer proxyId) {
    redis.delete(ProxyPoolKeys.healthHistory(proxyId));
  }
}
