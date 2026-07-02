package com.qadmin.biz.proxy;

import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URI;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.atomic.AtomicBoolean;

import com.qadmin.biz.proxy.ProxyStressService.LatencyCollector;
import com.qadmin.biz.proxy.ProxyStressService.ProgressCallback;
import com.qadmin.biz.proxy.ProxyStressService.StressRequest;
import com.qadmin.biz.proxy.entity.ProxyPool;

// 压测各模式实现（对齐 Go proxy_stress_modes.go / proxy_stress_socks_diag.go）
// 与 ProxyStressService 拆分以控制单文件体量；通过包级方法复用请求/Proxy 构建
final class ProxyStressModes {

  private ProxyStressModes() {}

  // ========== 定量模式 ==========

  static Map<String, Object> runCount(ProxyStressService svc, ProxyPool proxy, StressRequest req,
                                      ProgressCallback onProgress, AtomicBoolean cancelled) {
    int timeoutMs = req.timeoutSec * 1000;
    LatencyCollector collector = new LatencyCollector();
    long start = System.currentTimeMillis();
    ExecutorService pool = Executors.newFixedThreadPool(req.concurrency);
    Thread progress = startProgress(onProgress, collector, start, req.totalCount, req.concurrency, cancelled);
    try {
      List<Future<?>> futures = new ArrayList<>();
      for (int i = 0; i < req.totalCount && !cancelled.get(); i++) {
        futures.add(pool.submit(() -> svc.doRequestShared(proxy.getUrl(), req.method, req.targetUrl, timeoutMs, collector, cancelled)));
      }
      for (Future<?> f : futures) { try { f.get(); } catch (Exception ignore) {} }
    } finally {
      pool.shutdownNow();
      stopProgress(progress);
    }
    return buildResult(collector, System.currentTimeMillis() - start, req.concurrency);
  }

  // ========== 定时模式 ==========

  static Map<String, Object> runDuration(ProxyStressService svc, ProxyPool proxy, StressRequest req,
                                         ProgressCallback onProgress, AtomicBoolean cancelled) {
    int timeoutMs = req.timeoutSec * 1000;
    LatencyCollector collector = new LatencyCollector();
    long start = System.currentTimeMillis();
    long deadline = start + req.durationSec * 1000L;
    ExecutorService pool = Executors.newFixedThreadPool(req.concurrency);
    Thread progress = startProgress(onProgress, collector, start, 0, req.concurrency, cancelled);
    try {
      List<Future<?>> workers = new ArrayList<>();
      for (int w = 0; w < req.concurrency; w++) {
        workers.add(pool.submit(() -> {
          while (System.currentTimeMillis() < deadline && !cancelled.get()) {
            svc.doRequestShared(proxy.getUrl(), req.method, req.targetUrl, timeoutMs, collector, cancelled);
          }
        }));
      }
      for (Future<?> f : workers) { try { f.get(); } catch (Exception ignore) {} }
    } finally {
      pool.shutdownNow();
      stopProgress(progress);
    }
    return buildResult(collector, System.currentTimeMillis() - start, req.concurrency);
  }

  // ========== 阶梯模式 ==========

  static Map<String, Object> runStep(ProxyStressService svc, ProxyPool proxy, StressRequest req,
                                     ProgressCallback onProgress, AtomicBoolean cancelled) {
    int timeoutMs = req.timeoutSec * 1000;
    List<Map<String, Object>> stepResults = new ArrayList<>();
    LatencyCollector all = new LatencyCollector();
    long totalStart = System.currentTimeMillis();
    int finalConcurrency = 0;
    for (int concurrency : req.steps) {
      if (concurrency < 1 || cancelled.get()) continue;
      LatencyCollector step = runStepWindow(svc, proxy, req, concurrency, req.stepSeconds, onProgress, cancelled);
      long elapsed = req.stepSeconds * 1000L;
      Map<String, Object> stepRes = buildStepResult(step, elapsed, concurrency);
      stepResults.add(stepRes);
      all.merge(step);
      finalConcurrency = concurrency;
      if (onProgress != null) onProgress.onProgress(snap("step_complete", stepRes));
    }
    Map<String, Object> result = buildResult(all, System.currentTimeMillis() - totalStart, finalConcurrency);
    result.put("steps", stepResults);
    return result;
  }

  // ========== 探索模式 ==========

  static Map<String, Object> runExplore(ProxyStressService svc, ProxyPool proxy, StressRequest req,
                                        ProgressCallback onProgress, AtomicBoolean cancelled) {
    int timeoutMs = req.timeoutSec * 1000;
    List<Map<String, Object>> stepResults = new ArrayList<>();
    LatencyCollector all = new LatencyCollector();
    long totalStart = System.currentTimeMillis();
    long exploreDeadline = totalStart + req.durationSec * 1000L;
    int maxConcurrency = 0;
    int concurrency = 5;
    while (System.currentTimeMillis() < exploreDeadline && !cancelled.get()) {
      LatencyCollector step = runStepWindow(svc, proxy, req, concurrency, req.stepSeconds, onProgress, cancelled);
      Map<String, Object> stepRes = buildStepResult(step, req.stepSeconds * 1000L, concurrency);
      stepResults.add(stepRes);
      all.merge(step);
      if (onProgress != null) onProgress.onProgress(snap("step_complete", stepRes));
      double errorRate = (double) stepRes.get("errorRate");
      long p95 = ((Number) stepRes.get("latencyP95")).longValue();
      if (errorRate > req.errorThreshold || p95 > req.latencyThreshold) break;
      maxConcurrency = concurrency;
      concurrency *= 2;
    }
    int finalConcurrency = maxConcurrency != 0 ? maxConcurrency : (stepResults.isEmpty() ? 0 : ((Number) stepResults.get(0).get("concurrency")).intValue());
    Map<String, Object> result = buildResult(all, System.currentTimeMillis() - totalStart, finalConcurrency);
    result.put("steps", stepResults);
    result.put("maxConcurrency", maxConcurrency);
    return result;
  }

  // 单级压测窗口（阶梯/探索共用）：concurrency 个 worker 跑 seconds 秒
  private static LatencyCollector runStepWindow(ProxyStressService svc, ProxyPool proxy, StressRequest req,
                                                int concurrency, int seconds, ProgressCallback onProgress, AtomicBoolean cancelled) {
    int timeoutMs = req.timeoutSec * 1000;
    LatencyCollector collector = new LatencyCollector();
    long start = System.currentTimeMillis();
    long deadline = start + seconds * 1000L;
    ExecutorService pool = Executors.newFixedThreadPool(concurrency);
    Thread progress = startProgress(onProgress, collector, start, 0, concurrency, cancelled);
    try {
      List<Future<?>> workers = new ArrayList<>();
      for (int w = 0; w < concurrency; w++) {
        workers.add(pool.submit(() -> {
          while (System.currentTimeMillis() < deadline && !cancelled.get()) {
            svc.doRequestShared(proxy.getUrl(), req.method, req.targetUrl, timeoutMs, collector, cancelled);
          }
        }));
      }
      for (Future<?> f : workers) { try { f.get(); } catch (Exception ignore) {} }
    } finally {
      pool.shutdownNow();
      stopProgress(progress);
    }
    return collector;
  }

  // ========== 带宽模式 ==========

  static Map<String, Object> runBandwidth(ProxyStressService svc, ProxyPool proxy, StressRequest req,
                                          ProgressCallback onProgress, AtomicBoolean cancelled) {
    int timeoutMs = Math.max(req.timeoutSec * 1000, 60_000);
    LatencyCollector collector = new LatencyCollector();
    List<Double> speeds = new ArrayList<>();
    long totalBytes = 0, totalTimeMs = 0;
    long start = System.currentTimeMillis();
    for (int i = 0; i < req.bandwidthSamples && !cancelled.get(); i++) {
      long dlStart = System.currentTimeMillis();
      HttpURLConnection conn = null;
      try {
        conn = (HttpURLConnection) URI.create(req.bandwidthUrl).toURL().openConnection(svc.buildProxyShared(proxy.getUrl()));
        conn.setRequestMethod("GET");
        conn.setConnectTimeout(timeoutMs);
        conn.setReadTimeout(timeoutMs);
        int code = conn.getResponseCode();
        if (code < 200 || code >= 400) {
          collector.recordError("http_" + code, System.currentTimeMillis() - dlStart);
          continue;
        }
        long n = 0;
        try (InputStream is = conn.getInputStream()) {
          byte[] buf = new byte[65536];
          int r;
          while ((r = is.read(buf)) != -1) { n += r; if (cancelled.get()) break; }
        }
        long dlTime = System.currentTimeMillis() - dlStart;
        collector.recordSuccess(dlTime);
        totalBytes += n;
        totalTimeMs += dlTime;
        if (dlTime > 0) speeds.add((double) n * 8 / (dlTime / 1000.0) / 1_000_000);
        if (onProgress != null) {
          Map<String, Object> s = snap("progress", null);
          s.put("completed", (long) (i + 1));
          s.put("total", (long) req.bandwidthSamples);
          s.put("elapsedMs", System.currentTimeMillis() - start);
          onProgress.onProgress(s);
        }
      } catch (Exception e) {
        collector.recordError(ProxyStressService.classifyError(e), System.currentTimeMillis() - dlStart);
      } finally {
        if (conn != null) conn.disconnect();
      }
    }
    Map<String, Object> result = buildResult(collector, System.currentTimeMillis() - start, 1);
    if (!speeds.isEmpty()) {
      double sum = 0, min = speeds.get(0), max = speeds.get(0);
      for (double sp : speeds) { sum += sp; min = Math.min(min, sp); max = Math.max(max, sp); }
      double avg = sum / speeds.size();
      double variance = 0;
      for (double sp : speeds) variance += (sp - avg) * (sp - avg);
      double stdDev = Math.sqrt(variance / speeds.size());
      long speedBytesPerS = totalTimeMs > 0 ? totalBytes * 1000 / totalTimeMs : 0;
      Map<String, Object> bw = new LinkedHashMap<>();
      bw.put("downloadBytes", totalBytes);
      bw.put("downloadTimeMs", totalTimeMs);
      bw.put("speedBytesPerSec", speedBytesPerS);
      bw.put("speedMbps", round2(avg));
      bw.put("samples", speeds.size());
      bw.put("speedMinMbps", round2(min));
      bw.put("speedMaxMbps", round2(max));
      bw.put("speedAvgMbps", round2(avg));
      bw.put("speedStdDevMbps", round2(stdDev));
      result.put("bandwidth", bw);
    }
    return result;
  }

  // ========== SOCKS 诊断模式 ==========
  // Java 无原生 SOCKS 握手分段计时，握手拆分用整体连接耗时近似；IP 轮转/长连接稳定性实测；
  // DNS 泄漏检测降级（需 socks5 vs socks5h 双解析对比，JDK SOCKS 不暴露本地/远程解析开关，置 leakDetected=false + 说明）
  static Map<String, Object> runSocksDiag(ProxyStressService svc, ProxyPool proxy, StressRequest req,
                                          ProgressCallback onProgress, AtomicBoolean cancelled) {
    int timeoutMs = req.timeoutSec * 1000;
    int samples = req.socksSamples;
    long start = System.currentTimeMillis();
    LatencyCollector collector = new LatencyCollector();

    // 握手延迟拆分（用整体连接耗时近似 totalMs，分段无法精确拆）
    long totalHandshake = 0;
    int hsSamples = 0;
    Map<String, Integer> ipDist = new LinkedHashMap<>();
    String ipTarget = "http://ip-api.com/json/?fields=query";
    for (int i = 0; i < samples && !cancelled.get(); i++) {
      long t0 = System.currentTimeMillis();
      HttpURLConnection conn = null;
      try {
        conn = (HttpURLConnection) URI.create(ipTarget).toURL().openConnection(svc.buildProxyShared(proxy.getUrl()));
        conn.setRequestMethod("GET");
        conn.setConnectTimeout(timeoutMs);
        conn.setReadTimeout(timeoutMs);
        int code = conn.getResponseCode();
        long latency = System.currentTimeMillis() - t0;
        totalHandshake += latency;
        hsSamples++;
        if (code >= 200 && code < 400) {
          collector.recordSuccess(latency);
          try (InputStream is = conn.getInputStream()) {
            String body = new String(is.readAllBytes(), java.nio.charset.StandardCharsets.UTF_8);
            int qi = body.indexOf("\"query\"");
            if (qi >= 0) {
              int c = body.indexOf(':', qi);
              int q1 = body.indexOf('"', c + 1);
              int q2 = body.indexOf('"', q1 + 1);
              if (q1 >= 0 && q2 > q1) {
                String ip = body.substring(q1 + 1, q2);
                ipDist.merge(ip, 1, Integer::sum);
              }
            }
          }
        } else {
          collector.recordError("http_" + code, latency);
        }
      } catch (Exception e) {
        collector.recordError(ProxyStressService.classifyError(e), System.currentTimeMillis() - t0);
      } finally {
        if (conn != null) conn.disconnect();
      }
      if (onProgress != null) {
        Map<String, Object> s = snap("progress", null);
        s.put("completed", (long) (i + 1));
        s.put("total", (long) samples);
        s.put("elapsedMs", System.currentTimeMillis() - start);
        onProgress.onProgress(s);
      }
    }

    Map<String, Object> socksDiag = new LinkedHashMap<>();
    long avgHandshake = hsSamples > 0 ? totalHandshake / hsSamples : 0;
    Map<String, Object> handshake = new LinkedHashMap<>();
    handshake.put("tcpConnectMs", 0L);
    handshake.put("socksHandshakeMs", 0L);
    handshake.put("tlsHandshakeMs", 0L);
    handshake.put("firstByteMs", avgHandshake);
    handshake.put("totalMs", avgHandshake);
    handshake.put("samples", hsSamples);
    socksDiag.put("handshakeBreakdown", handshake);

    Map<String, Object> ipRotation = new LinkedHashMap<>();
    ipRotation.put("uniqueIps", new ArrayList<>(ipDist.keySet()));
    ipRotation.put("ipCount", ipDist.size());
    ipRotation.put("ipDist", ipDist);
    ipRotation.put("samples", hsSamples);
    socksDiag.put("ipRotation", ipRotation);

    Map<String, Object> dnsLeak = new LinkedHashMap<>();
    dnsLeak.put("socks5Direct", "");
    dnsLeak.put("socks5hProxy", "");
    dnsLeak.put("leakDetected", false);
    dnsLeak.put("explanation", "Java JDK SOCKS 不暴露本地/远程 DNS 解析开关，无法对比 socks5 与 socks5h 出口，DNS 泄漏检测降级");
    socksDiag.put("dnsLeak", dnsLeak);

    // 长连接稳定性：keepAliveSec 内周期请求，记录是否断连
    Map<String, Object> keepAlive = runKeepAliveProbe(svc, proxy, req, cancelled);
    socksDiag.put("keepAlive", keepAlive);

    socksDiag.put("reuseTest", null);

    Map<String, Object> result = buildResult(collector, System.currentTimeMillis() - start, 1);
    result.put("socksDiag", socksDiag);
    return result;
  }

  // 长连接稳定性探测
  private static Map<String, Object> runKeepAliveProbe(ProxyStressService svc, ProxyPool proxy, StressRequest req, AtomicBoolean cancelled) {
    int timeoutMs = req.timeoutSec * 1000;
    long start = System.currentTimeMillis();
    long deadline = start + req.keepAliveSec * 1000L;
    int sent = 0, ok = 0;
    boolean disconnected = false;
    long disconnectAt = 0;
    String error = null;
    while (System.currentTimeMillis() < deadline && !cancelled.get()) {
      HttpURLConnection conn = null;
      try {
        conn = (HttpURLConnection) URI.create("https://www.google.com").toURL().openConnection(svc.buildProxyShared(proxy.getUrl()));
        conn.setRequestMethod("HEAD");
        conn.setConnectTimeout(timeoutMs);
        conn.setReadTimeout(timeoutMs);
        int code = conn.getResponseCode();
        sent++;
        if (code >= 200 && code < 400) ok++;
      } catch (Exception e) {
        sent++;
        disconnected = true;
        disconnectAt = System.currentTimeMillis() - start;
        error = e.getMessage();
        break;
      } finally {
        if (conn != null) conn.disconnect();
      }
      try { Thread.sleep(1000); } catch (InterruptedException e) { Thread.currentThread().interrupt(); break; }
    }
    Map<String, Object> ka = new LinkedHashMap<>();
    ka.put("durationSec", req.keepAliveSec);
    ka.put("disconnected", disconnected);
    ka.put("disconnectAtMs", disconnectAt);
    ka.put("requestsSent", sent);
    ka.put("requestsOk", ok);
    if (error != null) ka.put("error", error);
    return ka;
  }

  // ========== 进度推送线程（每秒一次）==========

  private static Thread startProgress(ProgressCallback onProgress, LatencyCollector collector, long start,
                                      long total, int concurrency, AtomicBoolean cancelled) {
    if (onProgress == null) return null;
    Thread t = new Thread(() -> {
      while (!cancelled.get()) {
        try { Thread.sleep(1000); } catch (InterruptedException e) { return; }
        onProgress.onProgress(snapshot(collector, start, total, concurrency));
      }
    });
    t.setDaemon(true);
    t.start();
    return t;
  }

  private static void stopProgress(Thread t) {
    if (t != null) t.interrupt();
  }

  private static Map<String, Object> snapshot(LatencyCollector c, long start, long total, int concurrency) {
    long completed;
    long fail;
    List<Long> sorted;
    synchronized (c) {
      completed = c.successCount.get() + c.failCount.get();
      fail = c.failCount.get();
      sorted = new ArrayList<>(c.latencies);
    }
    double elapsed = (System.currentTimeMillis() - start) / 1000.0;
    double rps = elapsed > 0 ? completed / elapsed : 0;
    double errorRate = completed > 0 ? (double) fail / completed * 100 : 0;
    long avg = 0, p95 = 0;
    if (!sorted.isEmpty()) {
      Collections.sort(sorted);
      long sum = 0;
      for (long v : sorted) sum += v;
      avg = sum / sorted.size();
      p95 = sorted.get(percentileIndex(sorted.size(), 95));
    }
    Map<String, Object> s = new LinkedHashMap<>();
    s.put("type", "progress");
    s.put("completed", completed);
    s.put("total", total);
    s.put("rps", round2(rps));
    s.put("errorRate", round2(errorRate));
    s.put("latencyAvg", avg);
    s.put("latencyP95", p95);
    s.put("concurrency", concurrency);
    s.put("elapsedMs", System.currentTimeMillis() - start);
    return s;
  }

  private static Map<String, Object> snap(String type, Object data) {
    Map<String, Object> s = new LinkedHashMap<>();
    s.put("type", type);
    if (data != null) s.put("data", data);
    return s;
  }

  // ========== 结果构建 ==========

  private static Map<String, Object> buildResult(LatencyCollector c, long elapsedMs, int concurrency) {
    long success = c.successCount.get();
    long fail = c.failCount.get();
    long total = success + fail;
    double errorRate = total > 0 ? (double) fail / total * 100 : 0;
    long[] stats = computeLatencyStats(c.latencies);
    double rps = elapsedMs > 0 ? (double) total / (elapsedMs / 1000.0) : 0;
    Map<String, Object> r = new LinkedHashMap<>();
    r.put("durationMs", elapsedMs);
    r.put("concurrency", concurrency);
    r.put("totalRequests", total);
    r.put("successCount", success);
    r.put("failCount", fail);
    r.put("errorRate", round2(errorRate));
    r.put("latencyMin", stats[0]);
    r.put("latencyAvg", stats[1]);
    r.put("latencyP50", stats[2]);
    r.put("latencyP95", stats[3]);
    r.put("latencyP99", stats[4]);
    r.put("latencyMax", stats[5]);
    r.put("latencyStdDev", round2(stdDev(c.latencies, stats[1])));
    r.put("rps", round2(rps));
    r.put("errorBreakdown", new LinkedHashMap<>(c.errorBreakdown));
    return r;
  }

  private static Map<String, Object> buildStepResult(LatencyCollector c, long elapsedMs, int concurrency) {
    Map<String, Object> r = buildResult(c, elapsedMs, concurrency);
    r.remove("latencyMin");
    return r;
  }

  // [min, avg, p50, p95, p99, max]
  private static long[] computeLatencyStats(List<Long> latencies) {
    if (latencies.isEmpty()) return new long[]{0, 0, 0, 0, 0, 0};
    List<Long> sorted = new ArrayList<>(latencies);
    Collections.sort(sorted);
    int n = sorted.size();
    long sum = 0;
    for (long v : sorted) sum += v;
    long avg = sum / n;
    return new long[]{
        sorted.get(0), avg,
        sorted.get(percentileIndex(n, 50)),
        sorted.get(percentileIndex(n, 95)),
        sorted.get(percentileIndex(n, 99)),
        sorted.get(n - 1)
    };
  }

  private static double stdDev(List<Long> latencies, long avg) {
    if (latencies.isEmpty()) return 0;
    double variance = 0;
    for (long v : latencies) variance += (v - avg) * (double) (v - avg);
    return Math.sqrt(variance / latencies.size());
  }

  private static int percentileIndex(int n, int p) {
    int idx = (n * p) / 100 - 1;
    if (idx < 0) return 0;
    if (idx >= n) return n - 1;
    return idx;
  }

  private static double round2(double v) {
    return Math.round(v * 100) / 100.0;
  }
}
