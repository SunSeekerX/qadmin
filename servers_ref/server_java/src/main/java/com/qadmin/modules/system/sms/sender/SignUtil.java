package com.qadmin.modules.system.sms.sender;

import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;

import javax.crypto.Mac;
import javax.crypto.spec.SecretKeySpec;

// 云厂商 V3 签名工具（对齐 NestJS sms_sender.ts 的 sha256Hex/hmac256/percentCode）
public final class SignUtil {

  private SignUtil() {}

  // sha256 → 小写 hex
  public static String sha256Hex(String data) {
    try {
      MessageDigest md = MessageDigest.getInstance("SHA-256");
      return toHex(md.digest(data.getBytes(StandardCharsets.UTF_8)));
    } catch (Exception e) {
      throw new RuntimeException("SHA-256 计算失败", e);
    }
  }

  // HMAC-SHA256 原始字节（key 为字符串）
  public static byte[] hmac256(String key, String data) {
    return hmac256(key.getBytes(StandardCharsets.UTF_8), data);
  }

  // HMAC-SHA256 原始字节（key 为字节，用于腾讯多级派生）
  public static byte[] hmac256(byte[] key, String data) {
    try {
      Mac mac = Mac.getInstance("HmacSHA256");
      mac.init(new SecretKeySpec(key, "HmacSHA256"));
      return mac.doFinal(data.getBytes(StandardCharsets.UTF_8));
    } catch (Exception e) {
      throw new RuntimeException("HMAC-SHA256 计算失败", e);
    }
  }

  // 字节数组 → 小写 hex
  public static String toHex(byte[] bytes) {
    StringBuilder sb = new StringBuilder(bytes.length * 2);
    for (byte b : bytes) sb.append(Character.forDigit((b >> 4) & 0xF, 16)).append(Character.forDigit(b & 0xF, 16));
    return sb.toString();
  }

  // 阿里云 RPC 风格 percent 编码（空格→%20，*→%2A，~ 保留，对齐 NestJS percentCode）
  public static String percentCode(String str) {
    try {
      return java.net.URLEncoder.encode(str, StandardCharsets.UTF_8)
          .replace("+", "%20")
          .replace("*", "%2A")
          .replace("%7E", "~");
    } catch (Exception e) {
      throw new RuntimeException("percent 编码失败", e);
    }
  }
}
