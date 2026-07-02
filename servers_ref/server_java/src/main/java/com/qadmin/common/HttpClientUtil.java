package com.qadmin.common;

import java.net.URI;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.time.Duration;
import java.util.LinkedHashMap;
import java.util.Map;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

// 统一对外 HTTP 封装（对齐 NestJS server/src/common/http_logger.ts loggedFetch）
// 所有对外 HTTP 外呼走此封装：记录请求/响应（method/url/状态/耗时）日志，失败打完整堆栈
// 日志走 slf4j（禁用 System.out）；不做重试/降级，失败抛 RuntimeException 由调用方处理
public final class HttpClientUtil {

  private static final Logger log = LoggerFactory.getLogger(HttpClientUtil.class);
  // 单例 HttpClient（连接超时 10s），整库共用
  private static final HttpClient HTTP = HttpClient.newBuilder().connectTimeout(Duration.ofSeconds(10)).build();
  // 默认单次请求超时 15s（对齐各外呼原超时）
  private static final Duration DEFAULT_TIMEOUT = Duration.ofSeconds(15);
  // 日志正文截断长度（防止超长响应刷屏）
  private static final int BODY_LOG_LIMIT = 500;

  private HttpClientUtil() {}

  // 外呼结果：状态码 + 响应正文（对齐 loggedFetch 返回 Response 的最小信息）
  public static final class HttpResult {
    private final int status;
    private final String body;

    public HttpResult(int status, String body) {
      this.status = status;
      this.body = body;
    }

    public int getStatus() { return status; }

    public String getBody() { return body; }

    // 2xx 即成功
    public boolean isOk() { return status >= 200 && status < 300; }
  }

  // GET（headers 可空）
  public static HttpResult get(String url, Map<String, String> headers, String label) {
    return send("GET", url, headers, null, label);
  }

  // POST（headers 可空，body 可空）
  public static HttpResult post(String url, Map<String, String> headers, String body, String label) {
    return send("POST", url, headers, body, label);
  }

  // 核心外呼：构建请求 → 发送 → 记录交互日志 → 返回结果；失败打完整堆栈后抛 RuntimeException
  public static HttpResult send(String method, String url, Map<String, String> headers, String body, String label) {
    long start = System.currentTimeMillis();
    try {
      HttpRequest.Builder builder = HttpRequest.newBuilder(URI.create(url)).timeout(DEFAULT_TIMEOUT);
      if (headers != null) {
        for (Map.Entry<String, String> entry : headers.entrySet()) builder.header(entry.getKey(), entry.getValue());
      }
      if ("POST".equals(method)) {
        builder.POST(HttpRequest.BodyPublishers.ofString(body == null ? "" : body));
      } else if ("GET".equals(method)) {
        builder.GET();
      } else {
        builder.method(method, HttpRequest.BodyPublishers.ofString(body == null ? "" : body));
      }
      HttpResponse<String> res = HTTP.send(builder.build(), HttpResponse.BodyHandlers.ofString());
      long durationMs = System.currentTimeMillis() - start;
      logExchange(label, method, url, res.statusCode(), durationMs, res.body());
      return new HttpResult(res.statusCode(), res.body());
    } catch (Exception e) {
      long durationMs = System.currentTimeMillis() - start;
      // 失败打完整堆栈（slf4j 带 throwable，输出完整 stacktrace）
      log.error("[{}] {} {} 外呼失败 duration={}ms", label, method, url, durationMs, e);
      throw new RuntimeException("HTTP 外呼失败: " + method + " " + url, e);
    }
  }

  // 记录一次完整交互（method/url/状态/耗时 + 截断后的响应正文）
  private static void logExchange(String label, String method, String url, int status, long durationMs, String body) {
    log.debug("[{}] {} {} -> {} ({}ms) body={}", label, method, url, status, durationMs, truncate(body));
  }

  // 正文截断（仅日志用，超长截断加省略号）
  private static String truncate(String body) {
    if (body == null) return "";
    if (body.length() <= BODY_LOG_LIMIT) return body;
    return body.substring(0, BODY_LOG_LIMIT) + "...";
  }

  // x-www-form-urlencoded 请求头（外呼便捷）
  public static Map<String, String> formHeaders() {
    Map<String, String> headers = new LinkedHashMap<>();
    headers.put("Content-Type", "application/x-www-form-urlencoded");
    headers.put("Accept", "application/json");
    return headers;
  }

  // application/json 请求头（外呼便捷）
  public static Map<String, String> jsonHeaders() {
    Map<String, String> headers = new LinkedHashMap<>();
    headers.put("Content-Type", "application/json");
    headers.put("Accept", "application/json");
    return headers;
  }
}
