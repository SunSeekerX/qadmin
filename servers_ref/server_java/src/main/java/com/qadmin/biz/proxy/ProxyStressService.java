package com.qadmin.biz.proxy;

import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.InetSocketAddress;
import java.net.PasswordAuthentication;
import java.net.Proxy;
import java.net.URI;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicLong;

import com.qadmin.biz.proxy.core.ProxyPoolCore;
import com.qadmin.biz.proxy.entity.ProxyPool;
import com.qadmin.biz.proxy.mapper.ProxyPoolMapper;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Service;

// 代理压测服务（对齐 NestJS proxy_stress.service.ts + Go proxy_stress_*.go）
// 支持模式：count(定量)/duration(定时)/step(阶梯)/explore(探索)/bandwidth(带宽)/socks_diag(SOCKS 诊断)
// 经代理用 HttpURLConnection 并发打流量，采集延迟分位/错误分类；进度通过回调推送（SSE 消费）
// socks_diag：Java 无原生 SOCKS 握手分段计时，握手拆分用整体连接耗时近似 + IP 轮转/长连接稳定性实测，DNS 泄漏检测降级（见注释）
@Service
public class ProxyStressService {

  private static final Logger log = LoggerFactory.getLogger(ProxyStressService.class);

  private final ProxyPoolMapper proxyMapper;

  public ProxyStressService(ProxyPoolMapper proxyMapper) {
    this.proxyMapper = proxyMapper;
  }

  // ========== 预设目标 ==========

  public List<Map<String, Object>> getPresetTargets() {
    List<Map<String, Object>> list = new ArrayList<>();
    list.add(target("google", "Google", "https://www.google.com", "HEAD"));
    list.add(target("cloudflare", "Cloudflare", "https://1.1.1.1/cdn-cgi/trace", "GET"));
    list.add(target("openai", "OpenAI API", "https://api.openai.com/v1/models", "GET"));
    list.add(target("anthropic", "Anthropic API", "https://api.anthropic.com/v1/messages", "GET"));
    list.add(target("gemini", "Gemini API", "https://generativelanguage.googleapis.com/$discovery/rest", "GET"));
    list.add(target("httpbin", "HTTPBin", "https://httpbin.org/get", "GET"));
    return list;
  }

  private Map<String, Object> target(String id, String label, String url, String method) {
    Map<String, Object> m = new LinkedHashMap<>();
    m.put("id", id);
    m.put("label", label);
    m.put("url", url);
    m.put("method", method);
    return m;
  }

  // ========== 请求参数 ==========

  public static class StressRequest {
    public Integer proxyId;
    public String targetUrl;
    public String method;
    public String mode;
    public Integer concurrency;
    public Integer totalCount;
    public Integer durationSec;
    public Integer timeoutSec;
    public List<Integer> steps;
    public Integer stepSeconds;
    public String bandwidthUrl;
    public Integer bandwidthSamples;
    public Double errorThreshold;
    public Long latencyThreshold;
    public Integer socksSamples;
    public Integer keepAliveSec;

    public Integer getProxyId() { return proxyId; }
    public void setProxyId(Integer v) { this.proxyId = v; }
    public String getTargetUrl() { return targetUrl; }
    public void setTargetUrl(String v) { this.targetUrl = v; }
    public String getMethod() { return method; }
    public void setMethod(String v) { this.method = v; }
    public String getMode() { return mode; }
    public void setMode(String v) { this.mode = v; }
    public Integer getConcurrency() { return concurrency; }
    public void setConcurrency(Integer v) { this.concurrency = v; }
    public Integer getTotalCount() { return totalCount; }
    public void setTotalCount(Integer v) { this.totalCount = v; }
    public Integer getDurationSec() { return durationSec; }
    public void setDurationSec(Integer v) { this.durationSec = v; }
    public Integer getTimeoutSec() { return timeoutSec; }
    public void setTimeoutSec(Integer v) { this.timeoutSec = v; }
    public List<Integer> getSteps() { return steps; }
    public void setSteps(List<Integer> v) { this.steps = v; }
    public Integer getStepSeconds() { return stepSeconds; }
    public void setStepSeconds(Integer v) { this.stepSeconds = v; }
    public String getBandwidthUrl() { return bandwidthUrl; }
    public void setBandwidthUrl(String v) { this.bandwidthUrl = v; }
    public Integer getBandwidthSamples() { return bandwidthSamples; }
    public void setBandwidthSamples(Integer v) { this.bandwidthSamples = v; }
    public Double getErrorThreshold() { return errorThreshold; }
    public void setErrorThreshold(Double v) { this.errorThreshold = v; }
    public Long getLatencyThreshold() { return latencyThreshold; }
    public void setLatencyThreshold(Long v) { this.latencyThreshold = v; }
    public Integer getSocksSamples() { return socksSamples; }
    public void setSocksSamples(Integer v) { this.socksSamples = v; }
    public Integer getKeepAliveSec() { return keepAliveSec; }
    public void setKeepAliveSec(Integer v) { this.keepAliveSec = v; }
  }

  // 进度回调
  public interface ProgressCallback {
    void onProgress(Map<String, Object> snapshot);
  }

  // ========== 校验与上限（对齐 validateAndClamp）==========

  private static final List<String> VALID_MODES = List.of("count", "duration", "step", "bandwidth", "explore", "socks_diag");
  private static final List<String> VALID_METHODS = List.of("HEAD", "GET", "POST", "PUT", "DELETE", "OPTIONS");

  private int clampInt(Integer val, int min, int def, int max) {
    int v = val == null ? def : val;
    if (v < min) v = def;
    if (v > max) v = max;
    return v;
  }

  private void validateAndClamp(StressRequest req) {
    if (req.targetUrl == null || req.targetUrl.isEmpty()) req.targetUrl = "https://www.google.com";
    if (req.method == null || !VALID_METHODS.contains(req.method)) req.method = "HEAD";
    if (req.mode == null || !VALID_MODES.contains(req.mode)) throw new IllegalArgumentException("无效的压测模式: " + req.mode);

    req.concurrency = clampInt(req.concurrency, 1, 10, 500);
    req.totalCount = clampInt(req.totalCount, 1, 100, 100000);
    req.durationSec = clampInt(req.durationSec, 1, 10, 300);
    req.timeoutSec = clampInt(req.timeoutSec, 1, 15, 60);

    if ("step".equals(req.mode)) {
      if (req.steps == null || req.steps.isEmpty()) req.steps = new ArrayList<>(List.of(10, 50, 100, 200));
      if (req.steps.size() > 10) req.steps = req.steps.subList(0, 10);
      for (int i = 0; i < req.steps.size(); i++) req.steps.set(i, clampInt(req.steps.get(i), 1, 10, 1000));
      req.stepSeconds = clampInt(req.stepSeconds, 5, 10, 60);
    }
    if ("bandwidth".equals(req.mode)) {
      if (req.bandwidthUrl == null || req.bandwidthUrl.isEmpty()) req.bandwidthUrl = "https://speed.cloudflare.com/__down?bytes=10000000";
      req.bandwidthSamples = clampInt(req.bandwidthSamples, 1, 3, 20);
    }
    if ("explore".equals(req.mode)) {
      req.errorThreshold = (double) clampInt(req.errorThreshold == null ? null : req.errorThreshold.intValue(), 1, 15, 100);
      req.latencyThreshold = (long) clampInt(req.latencyThreshold == null ? null : req.latencyThreshold.intValue(), 100, 5000, 30000);
      req.stepSeconds = clampInt(req.stepSeconds, 5, 10, 60);
    }
    if ("socks_diag".equals(req.mode)) {
      req.socksSamples = clampInt(req.socksSamples, 1, 5, 20);
      req.keepAliveSec = clampInt(req.keepAliveSec, 5, 30, 120);
    }
  }

  // ========== 执行入口 ==========

  // 执行压测（带进度回调 + 取消标志）
  public Map<String, Object> runStressTest(StressRequest req, ProgressCallback onProgress, AtomicBoolean cancelled) {
    ProxyPool proxy = proxyMapper.selectById(req.proxyId);
    if (proxy == null) throw new IllegalArgumentException("代理 " + req.proxyId + " 不存在");
    validateAndClamp(req);

    log.info("[proxy] 开始压测: 代理={} mode={} concurrency={} target={}", proxy.getName(), req.mode, req.concurrency, req.targetUrl);

    Map<String, Object> result;
    switch (req.mode) {
      case "step" -> result = runStepMode(proxy, req, onProgress, cancelled);
      case "duration" -> result = runDurationMode(proxy, req, onProgress, cancelled);
      case "bandwidth" -> result = runBandwidthMode(proxy, req, onProgress, cancelled);
      case "explore" -> result = runExploreMode(proxy, req, onProgress, cancelled);
      case "socks_diag" -> result = runSocksDiagMode(proxy, req, onProgress, cancelled);
      default -> result = runCountMode(proxy, req, onProgress, cancelled);
    }

    result.put("proxyId", proxy.getId());
    result.put("proxyName", proxy.getName());
    result.put("proxyUrl", ProxyPoolCore.maskProxyUrl(proxy.getUrl()));
    result.put("targetUrl", req.targetUrl);
    result.put("mode", req.mode);
    log.info("[proxy] 压测完成: 代理={} total={} success={} fail={}",
        proxy.getName(), result.get("totalRequests"), result.get("successCount"), result.get("failCount"));
    return result;
  }

  // ========== Proxy 构建 ==========

  private Proxy buildProxy(String proxyUrl) {
    URI u = URI.create(proxyUrl);
    String scheme = u.getScheme() == null ? "" : u.getScheme().toLowerCase();
    if (u.getUserInfo() != null) {
      String[] parts = u.getUserInfo().split(":", 2);
      String user = parts[0];
      String pass = parts.length > 1 ? parts[1] : "";
      java.net.Authenticator.setDefault(new java.net.Authenticator() {
        @Override
        protected PasswordAuthentication getPasswordAuthentication() {
          return new PasswordAuthentication(user, pass.toCharArray());
        }
      });
    }
    if (scheme.startsWith("socks")) return new Proxy(Proxy.Type.SOCKS, new InetSocketAddress(u.getHost(), u.getPort()));
    return new Proxy(Proxy.Type.HTTP, new InetSocketAddress(u.getHost(), u.getPort()));
  }

  // 单次请求：经代理打 targetUrl，记录到 collector
  private void doRequest(String proxyUrl, String method, String targetUrl, int timeoutMs, LatencyCollector collector, AtomicBoolean cancelled) {
    if (cancelled.get()) return;
    long start = System.currentTimeMillis();
    HttpURLConnection conn = null;
    try {
      conn = (HttpURLConnection) URI.create(targetUrl).toURL().openConnection(buildProxy(proxyUrl));
      conn.setRequestMethod(method);
      conn.setConnectTimeout(timeoutMs);
      conn.setReadTimeout(timeoutMs);
      conn.setInstanceFollowRedirects(false);
      int code = conn.getResponseCode();
      long latency = System.currentTimeMillis() - start;
      // 读掉响应体（非 HEAD）
      if (!"HEAD".equals(method)) {
        try (InputStream is = (code >= 200 && code < 400) ? conn.getInputStream() : conn.getErrorStream()) {
          if (is != null) is.readAllBytes();
        } catch (Exception ignore) {}
      }
      if (code >= 200 && code < 400) collector.recordSuccess(latency);
      else collector.recordError("http_" + code, latency);
    } catch (Exception e) {
      if (cancelled.get()) return;
      collector.recordError(classifyError(e), System.currentTimeMillis() - start);
    } finally {
      if (conn != null) conn.disconnect();
    }
  }

  // ========== 各模式（在 ProxyStressModes 帮助类里实现）==========

  Map<String, Object> runCountMode(ProxyPool proxy, StressRequest req, ProgressCallback onProgress, AtomicBoolean cancelled) {
    return ProxyStressModes.runCount(this, proxy, req, onProgress, cancelled);
  }

  Map<String, Object> runDurationMode(ProxyPool proxy, StressRequest req, ProgressCallback onProgress, AtomicBoolean cancelled) {
    return ProxyStressModes.runDuration(this, proxy, req, onProgress, cancelled);
  }

  Map<String, Object> runStepMode(ProxyPool proxy, StressRequest req, ProgressCallback onProgress, AtomicBoolean cancelled) {
    return ProxyStressModes.runStep(this, proxy, req, onProgress, cancelled);
  }

  Map<String, Object> runExploreMode(ProxyPool proxy, StressRequest req, ProgressCallback onProgress, AtomicBoolean cancelled) {
    return ProxyStressModes.runExplore(this, proxy, req, onProgress, cancelled);
  }

  Map<String, Object> runBandwidthMode(ProxyPool proxy, StressRequest req, ProgressCallback onProgress, AtomicBoolean cancelled) {
    return ProxyStressModes.runBandwidth(this, proxy, req, onProgress, cancelled);
  }

  Map<String, Object> runSocksDiagMode(ProxyPool proxy, StressRequest req, ProgressCallback onProgress, AtomicBoolean cancelled) {
    return ProxyStressModes.runSocksDiag(this, proxy, req, onProgress, cancelled);
  }

  // 包级可见，供 modes 复用
  void doRequestShared(String proxyUrl, String method, String targetUrl, int timeoutMs, LatencyCollector collector, AtomicBoolean cancelled) {
    doRequest(proxyUrl, method, targetUrl, timeoutMs, collector, cancelled);
  }

  Proxy buildProxyShared(String proxyUrl) { return buildProxy(proxyUrl); }

  // ========== 错误分类（对齐 classifyError）==========

  static String classifyError(Exception e) {
    String msg = e.getMessage() == null ? e.getClass().getSimpleName() : e.getMessage();
    String m = msg.toLowerCase();
    if (containsAny(m, "timeout", "timed out", "deadline")) return "timeout";
    if (containsAny(m, "connection refused", "refused")) return "conn_refused";
    if (containsAny(m, "socks")) return "socks_error";
    if (containsAny(m, "tls", "ssl", "certificate", "x509", "handshake")) return "tls_error";
    if (containsAny(m, "no such host", "unknownhost", "lookup")) return "dns_error";
    if (containsAny(m, "connection reset", "broken pipe", "eof")) return "conn_reset";
    if (containsAny(m, "too many open")) return "fd_exhaustion";
    return "other";
  }

  private static boolean containsAny(String s, String... subs) {
    for (String sub : subs) if (s.contains(sub)) return true;
    return false;
  }

  // ========== 延迟收集器 ==========

  static final class LatencyCollector {
    final List<Long> latencies = new ArrayList<>();
    final AtomicLong successCount = new AtomicLong();
    final AtomicLong failCount = new AtomicLong();
    final Map<String, Long> errorBreakdown = new LinkedHashMap<>();

    synchronized void recordSuccess(long latencyMs) {
      latencies.add(latencyMs);
      successCount.incrementAndGet();
    }

    synchronized void recordError(String type, long latencyMs) {
      if (latencyMs > 0) latencies.add(latencyMs);
      failCount.incrementAndGet();
      errorBreakdown.merge(type, 1L, Long::sum);
    }

    synchronized void merge(LatencyCollector other) {
      latencies.addAll(other.latencies);
      successCount.addAndGet(other.successCount.get());
      failCount.addAndGet(other.failCount.get());
      other.errorBreakdown.forEach((k, v) -> errorBreakdown.merge(k, v, Long::sum));
    }
  }
}
