package com.qadmin.common;

import java.net.URI;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.nio.charset.Charset;
import java.time.Duration;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

// 请求 IP / 地理位置 / 浏览器信息提取（对齐 NestJS shared.service.ts getReqIP+getLocation + log.service UAParser）
public final class IpUtil {

  private static final Logger log = LoggerFactory.getLogger(IpUtil.class);
  private static final ObjectMapper MAPPER = new ObjectMapper();
  // GBK 解码 pconline 返回体（对齐 NestJS iconv.decode(data,'gbk')）
  private static final Charset GBK = Charset.forName("GBK");
  // JDK HttpClient 自包含实现，避免依赖未就绪的 HttpClientUtil（任务约定）
  private static final HttpClient HTTP = HttpClient.newBuilder()
      .connectTimeout(Duration.ofSeconds(3))
      .build();
  // 从 UA 字符串抽版本号：紧跟名称后的 数字串（如 "Chrome/120.0.0.0" → 120.0.0.0）
  private static final Pattern VER = Pattern.compile("[/ ]([0-9][0-9._]*)");

  private IpUtil() {}

  // 取客户端 IP：优先 x-forwarded-for，否则 remoteAddr，去掉 IPv4-mapped 前缀
  public static String getReqIp(jakarta.servlet.http.HttpServletRequest req) {
    String xff = req.getHeader("x-forwarded-for");
    String ip = (xff != null && !xff.isEmpty()) ? xff.split(",")[0].trim() : req.getRemoteAddr();
    if (ip == null) ip = "";
    return ip.replace("::ffff:", "");
  }

  // 内网 IP 判定（对齐 NestJS IsLAN，用于跳过外部地理位置查询）
  public static boolean isLan(String ip) {
    if (ip == null || ip.isEmpty()) return false;
    String low = ip.toLowerCase();
    if (low.equals("localhost") || low.equals("::1")) return true;
    String[] parts = ip.split("\\.");
    if (parts.length != 4) return false;
    try {
      long a = 0;
      a += (long) Integer.parseInt(parts[0]) << 24;
      a += (long) Integer.parseInt(parts[1]) << 16;
      a += (long) Integer.parseInt(parts[2]) << 8;
      a += Integer.parseInt(parts[3]);
      long high = (a >> 16) & 0xffff;
      return (high >> 8) == 0x7f || (high >> 8) == 0xa || high == 0xc0a8 || (high >= 0xac10 && high <= 0xac1f);
    } catch (NumberFormatException e) {
      return false;
    }
  }

  // 通过 IP 获取地理位置（对齐 NestJS getLocation）：内网→"内网IP"，公网调 pconline GBK 解码取 省+市，异常→"未知"
  public static String getLocation(String ip) {
    if (isLan(ip)) return "内网IP";
    try {
      HttpRequest request = HttpRequest.newBuilder()
          .uri(URI.create("http://whois.pconline.com.cn/ipJson.jsp?ip=" + ip + "&json=true"))
          .timeout(Duration.ofSeconds(3))
          .GET()
          .build();
      HttpResponse<byte[]> resp = HTTP.send(request, HttpResponse.BodyHandlers.ofByteArray());
      String body = new String(resp.body(), GBK);
      JsonNode node = MAPPER.readTree(body);
      String pro = node.path("pro").asText("");
      String city = node.path("city").asText("");
      return pro + " " + city;
    } catch (Exception e) {
      log.warn("[ip] 获取地理位置失败 ip={}", ip);
      System.err.println(stack(e));
      return "未知";
    }
  }

  // UA 解析返回 [浏览器名+主版本, 系统名+版本]（对齐 NestJS ua-parser-js 写库形态：browser.name+主版本号 / os.name+版本）
  public static String[] parseUa(String ua) {
    if (ua == null) ua = "";
    // 浏览器：取名称 + 主版本号（如 Chrome120、Edge120），对齐 browser.version.split('.')[0]
    String browser = "Unknown";
    if (ua.contains("Edg")) browser = "Edge" + major(verAfter(ua, "Edg"));
    else if (ua.contains("Chrome")) browser = "Chrome" + major(verAfter(ua, "Chrome"));
    else if (ua.contains("Firefox")) browser = "Firefox" + major(verAfter(ua, "Firefox"));
    else if (ua.contains("Safari")) browser = "Safari" + major(verAfter(ua, "Version"));
    // 系统：取名称 + 版本（如 Windows10、Mac OS10.15.7），对齐 os.name+os.version
    String os = "Unknown";
    if (ua.contains("Windows NT")) os = "Windows" + winName(verAfter(ua, "Windows NT"));
    else if (ua.contains("Windows")) os = "Windows";
    else if (ua.contains("Mac OS X")) os = "Mac OS" + dotVer(verAfter(ua, "Mac OS X"));
    else if (ua.contains("Android")) os = "Android" + verAfter(ua, "Android");
    else if (ua.contains("iPhone OS")) os = "iOS" + dotVer(verAfter(ua, "iPhone OS"));
    else if (ua.contains("iPad") || ua.contains("iPhone")) os = "iOS";
    else if (ua.contains("Linux")) os = "Linux";
    return new String[]{browser, os};
  }

  // 取关键字后第一段版本号（无则空串）
  private static String verAfter(String ua, String key) {
    int idx = ua.indexOf(key);
    if (idx < 0) return "";
    String rest = ua.substring(idx + key.length());
    Matcher m = VER.matcher(rest);
    if (m.find() && m.start() <= 1) return m.group(1);
    return "";
  }

  // 取主版本号（第一个点前）
  private static String major(String ver) {
    if (ver == null || ver.isEmpty()) return "";
    int dot = ver.indexOf('.');
    return dot < 0 ? ver : ver.substring(0, dot);
  }

  // 下划线版本转点分（Mac/iOS UA 用 10_15_7 形式）
  private static String dotVer(String ver) {
    return ver == null ? "" : ver.replace('_', '.');
  }

  // Windows NT 版本号映射到产品名（对齐 ua-parser-js os.version：NT 10.0 → Windows10）
  private static String winName(String nt) {
    return switch (nt) {
      case "10.0" -> "10";
      case "6.3" -> "8.1";
      case "6.2" -> "8";
      case "6.1" -> "7";
      case "6.0" -> "Vista";
      case "5.1", "5.2" -> "XP";
      default -> nt;
    };
  }

  // 完整异常堆栈字符串（catch 必须打印完整堆栈）
  private static String stack(Throwable e) {
    java.io.StringWriter sw = new java.io.StringWriter();
    e.printStackTrace(new java.io.PrintWriter(sw));
    return sw.toString();
  }
}
