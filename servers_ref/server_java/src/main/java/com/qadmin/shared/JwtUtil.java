package com.qadmin.shared;

import java.nio.charset.StandardCharsets;
import java.util.Base64;
import java.util.LinkedHashMap;
import java.util.Map;

import javax.crypto.Mac;
import javax.crypto.spec.SecretKeySpec;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.config.AppProperties;
import org.springframework.stereotype.Component;

// HS256 JWT（手写实现）：兼容任意长度 secret，与 NestJS(jsonwebtoken)/Go(golang-jwt) 互验
// claims 对齐 NestJS Payload：{userId, pv, sid, tenantId, sat, idle} + iat/exp（秒）
@Component
public class JwtUtil {

  private static final Base64.Encoder B64 = Base64.getUrlEncoder().withoutPadding();
  private static final Base64.Decoder B64D = Base64.getUrlDecoder();
  private static final String HEADER_JSON = "{\"alg\":\"HS256\",\"typ\":\"JWT\"}";

  private final byte[] secret;
  private final long idleSeconds;
  private final ObjectMapper mapper = new ObjectMapper();

  public JwtUtil(AppProperties props) {
    String s = props.getJwtSecret();
    if (s == null || s.isEmpty()) {
      throw new IllegalStateException("jwt-secret 未配置：必须设置非空 JWT_SECRET（禁止回退默认值）");
    }
    this.secret = s.getBytes(StandardCharsets.UTF_8);
    this.idleSeconds = props.getAdminSessionIdlePeriod();
  }

  public static class Payload {
    public Integer userId;
    public Integer pv;
    public String sid;
    public Integer tenantId;
    public Long exp;
    public Long iat;
    public Long sat;
    public Long idle;
  }

  // 签发
  public String sign(int userId, int pv, String sid, Integer tenantId, long ttlSeconds) {
    long now = System.currentTimeMillis() / 1000;
    Map<String, Object> claims = new LinkedHashMap<>();
    claims.put("userId", userId);
    claims.put("pv", pv);
    if (sid != null) claims.put("sid", sid);
    if (tenantId != null) claims.put("tenantId", tenantId);
    claims.put("iat", now);
    claims.put("sat", now);
    claims.put("idle", Math.min(idleSeconds, ttlSeconds));
    claims.put("exp", now + ttlSeconds);
    try {
      String header = B64.encodeToString(HEADER_JSON.getBytes(StandardCharsets.UTF_8));
      String body = B64.encodeToString(mapper.writeValueAsBytes(claims));
      String signingInput = header + "." + body;
      String sig = B64.encodeToString(hmac(signingInput.getBytes(StandardCharsets.UTF_8)));
      return signingInput + "." + sig;
    } catch (Exception e) {
      throw new RuntimeException("JWT 签发失败", e);
    }
  }

  // 校验签名 + 过期，返回 payload；失败返回 null
  public Payload verify(String token) {
    return parse(token, false);
  }

  // 解析（ignoreExpiry=true 容忍过期，用于 logout 清理过期 token 的服务端状态）
  public Payload parse(String token, boolean ignoreExpiry) {
    if (token == null) return null;
    String[] parts = token.split("\\.");
    if (parts.length != 3) return null;
    try {
      String signingInput = parts[0] + "." + parts[1];
      byte[] expected = hmac(signingInput.getBytes(StandardCharsets.UTF_8));
      byte[] actual = B64D.decode(parts[2]);
      if (!MessageDigestEquals(expected, actual)) return null;
      JsonNode node = mapper.readTree(B64D.decode(parts[1]));
      Payload p = new Payload();
      if (node.hasNonNull("userId")) p.userId = node.get("userId").asInt();
      if (node.hasNonNull("pv")) p.pv = node.get("pv").asInt();
      if (node.hasNonNull("sid")) p.sid = node.get("sid").asText();
      if (node.hasNonNull("tenantId")) p.tenantId = node.get("tenantId").asInt();
      if (node.hasNonNull("exp")) p.exp = node.get("exp").asLong();
      if (node.hasNonNull("iat")) p.iat = node.get("iat").asLong();
      if (node.hasNonNull("sat")) p.sat = node.get("sat").asLong();
      if (node.hasNonNull("idle")) p.idle = node.get("idle").asLong();
      if (!ignoreExpiry && (p.exp == null || p.exp <= System.currentTimeMillis() / 1000)) return null;
      return p;
    } catch (Exception e) {
      return null;
    }
  }

  private byte[] hmac(byte[] data) throws Exception {
    Mac mac = Mac.getInstance("HmacSHA256");
    mac.init(new SecretKeySpec(secret, "HmacSHA256"));
    return mac.doFinal(data);
  }

  // 定长比较防时序攻击
  private static boolean MessageDigestEquals(byte[] a, byte[] b) {
    return java.security.MessageDigest.isEqual(a, b);
  }
}
