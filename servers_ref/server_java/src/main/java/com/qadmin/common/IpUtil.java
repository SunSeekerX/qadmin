package com.qadmin.common;

import java.net.URI;
import java.net.URLEncoder;
import java.net.InetAddress;
import java.net.UnknownHostException;
import java.nio.charset.StandardCharsets;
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
      .followRedirects(HttpClient.Redirect.NEVER)
      .build();
  // 与主端 ssrf_guard 的 IPv4 保留段保持一致。
  private static final long[][] PRIVATE_IPV4 = {
      {0x00000000L, 8}, {0x0a000000L, 8}, {0x64400000L, 10}, {0x7f000000L, 8}, {0xa9fe0000L, 16},
      {0xac100000L, 12}, {0xc0000000L, 24}, {0xc0000200L, 24}, {0xc0a80000L, 16}, {0xc6120000L, 15},
      {0xc6336400L, 24}, {0xcb007100L, 24}, {0xe0000000L, 4}, {0xf0000000L, 4},
  };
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
    if ("localhost".equalsIgnoreCase(ip)) return true;
    InetAddress address = parseLiteral(ip);
    return address != null && isLan(address);
  }

  // 先限制为 IP 字面量，再使用 JDK 解析，避免对无效 X-Forwarded-For 发起 DNS 查询。
  private static InetAddress parseLiteral(String ip) {
    if (ip == null || ip.isEmpty()) return null;
    if (ip.indexOf(':') >= 0) {
      if (!ip.matches("[0-9a-fA-F:.]+")) return null;
    } else {
      String[] parts = ip.split("\\.", -1);
      if (parts.length != 4) return null;
      for (String part : parts) {
        if (!part.matches("0|[1-9][0-9]{0,2}") || Integer.parseInt(part) > 255) return null;
      }
    }
    try {
      return InetAddress.getByName(ip);
    } catch (UnknownHostException e) {
      return null;
    }
  }

  private static boolean isLan(InetAddress ip) {
    byte[] bytes = ip.getAddress();
    if (bytes.length == 4) {
      long value = 0;
      for (byte item : bytes) value = (value << 8) | Byte.toUnsignedInt(item);
      for (long[] range : PRIVATE_IPV4) {
        long mask = (0xffffffffL << (32 - (int) range[1])) & 0xffffffffL;
        if ((value & mask) == range[0]) return true;
      }
      return false;
    }
    int first = Byte.toUnsignedInt(bytes[0]), second = Byte.toUnsignedInt(bytes[1]);
    return ip.isAnyLocalAddress() || ip.isLoopbackAddress()
        || (first & 0xfe) == 0xfc
        || (first == 0xfe && ((second & 0xc0) == 0x80 || (second & 0xc0) == 0xc0))
        || first == 0xff
        || (first == 0x20 && second == 0x01 && Byte.toUnsignedInt(bytes[2]) == 0x0d && Byte.toUnsignedInt(bytes[3]) == 0xb8);
  }

  // 通过 IP 获取地理位置（对齐 NestJS getLocation）：内网→"内网IP"，公网调 pconline GBK 解码取 省+市，异常→"未知"
  public static String getLocation(String ip, boolean enabled) {
    InetAddress address = parseLiteral(ip);
    if (address == null) return "未知";
    if (isLan(address)) return "内网IP";
    if (!enabled) return "未知";
    try {
      HttpRequest request = HttpRequest.newBuilder()
          .uri(URI.create("https://whois.pconline.com.cn/ipJson.jsp?ip=" + URLEncoder.encode(ip, StandardCharsets.UTF_8) + "&json=true"))
          .timeout(Duration.ofSeconds(3))
          .GET()
          .build();
      HttpResponse<byte[]> resp = HTTP.send(request, HttpResponse.BodyHandlers.ofByteArray());
      if (resp.statusCode() < 200 || resp.statusCode() >= 300) return "未知";
      String body = new String(resp.body(), GBK);
      JsonNode node = MAPPER.readTree(body);
      String pro = node.path("pro").asText("");
      String city = node.path("city").asText("");
      return pro + " " + city;
    } catch (Exception e) {
      log.warn("[ip] 获取地理位置失败 ip={}", ip, e);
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
}
