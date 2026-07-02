package com.qadmin.biz.proxy.core;

import java.util.LinkedHashMap;
import java.util.Map;
import java.util.regex.Pattern;

// 代理池核心 — 纯工具（无 DI 依赖），对齐 NestJS proxy_pool_core.ts / Go core
public final class ProxyPoolCore {

  private ProxyPoolCore() {}

  // URL 校验正则：protocol://[user:pass@]host:port
  // socks4 已移除（[人工决策-2026-06-08 03:13:58]），保留 socks5 家族全集，与 NestJS/Go 一致
  public static final Pattern URL_PATTERN = Pattern.compile(
      "(?i)^(https?|socks5\\+tls|socks5h|socks5)://([^:@]+:[^:@]+@)?[^:/?#]+:\\d+$");

  public static boolean isValidProxyUrl(String url) {
    return url != null && URL_PATTERN.matcher(url).matches();
  }

  // 清洗 transportConfig：去掉 null 字段，空对象返回 null（不存数据库），对齐 sanitizeTransportConfig
  public static Map<String, Object> sanitizeTransportConfig(Map<String, Object> tc) {
    if (tc == null) return null;
    Map<String, Object> cleaned = new LinkedHashMap<>();
    for (Map.Entry<String, Object> e : tc.entrySet()) {
      if (e.getValue() != null) cleaned.put(e.getKey(), e.getValue());
    }
    return cleaned.isEmpty() ? null : cleaned;
  }

  // 脱敏代理 URL（去除凭据），对齐 NestJS maskProxyUrl
  public static String maskProxyUrl(String url) {
    if (url == null) return "";
    try {
      java.net.URI u = java.net.URI.create(url);
      String userInfo = u.getUserInfo();
      if (userInfo == null) return url;
      String masked = "***:***";
      int at = url.indexOf('@');
      int schemeEnd = url.indexOf("://");
      if (at > 0 && schemeEnd > 0) {
        return url.substring(0, schemeEnd + 3) + masked + url.substring(at);
      }
      return url;
    } catch (Exception e) {
      return url;
    }
  }

  // 按 HTTP 状态码归类代理错误类型（对齐 NestJS classifyProxyErrorFromStatus）
  public static String classifyProxyErrorFromStatus(Integer statusCode) {
    if (statusCode == null || statusCode == 0) return "connect";
    if (statusCode == 429) return "429";
    if (statusCode >= 500) return "5xx";
    if (statusCode == 408 || statusCode == 504) return "timeout";
    return "other";
  }
}
