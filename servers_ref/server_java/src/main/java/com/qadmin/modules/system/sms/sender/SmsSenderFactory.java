package com.qadmin.modules.system.sms.sender;

import java.time.Instant;
import java.time.ZoneOffset;
import java.time.format.DateTimeFormatter;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;
import java.util.UUID;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.common.HttpClientUtil;
import com.qadmin.modules.system.sms.entity.SmsChannel;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Component;

// 短信发送器工厂（对齐 NestJS createSmsSender）
// 内置渠道：debug（仅打印）/ http（通用 HTTP 网关）/ aliyun / tencent；其余返回未实现
// 外呼统一走 HttpClientUtil（记录请求/响应日志，失败打完整堆栈）
@Component
public class SmsSenderFactory {

  private static final Logger log = LoggerFactory.getLogger(SmsSenderFactory.class);

  private final ObjectMapper mapper;

  public SmsSenderFactory(ObjectMapper mapper) {
    this.mapper = mapper;
  }

  // 按渠道编码取发送器
  public SmsSender create(String code) {
    if ("http".equals(code)) return new HttpSender();
    if ("debug".equals(code)) return new DebugSender();
    if ("aliyun".equals(code)) return new AliyunSender();
    if ("tencent".equals(code)) return new TencentSender();
    return new UnsupportedSender(code);
  }

  // ========== debug：仅打印（开发用） ==========

  private static class DebugSender implements SmsSender {
    @Override
    public SmsSendResult send(SmsChannel channel, String mobile, String content, String apiTemplateId, Map<String, Object> params) {
      log.debug("[SMS-DEBUG] -> {}: {}", mobile, content);
      return SmsSendResult.ok();
    }
  }

  // ========== http：通用 HTTP 网关 ==========

  private class HttpSender implements SmsSender {
    @Override
    public SmsSendResult send(SmsChannel channel, String mobile, String content, String apiTemplateId, Map<String, Object> params) {
      if (channel.getApiUrl() == null || channel.getApiUrl().isEmpty()) return SmsSendResult.fail("http 渠道未配置网关地址");
      try {
        Map<String, Object> body = new HashMap<>();
        body.put("mobile", mobile);
        body.put("content", content);
        body.put("signature", channel.getSignature());
        body.put("apiKey", channel.getApiKey());
        body.put("apiTemplateId", apiTemplateId);
        body.put("params", params);
        Map<String, String> headers = new LinkedHashMap<>();
        headers.put("Content-Type", "application/json");
        HttpClientUtil.HttpResult res = HttpClientUtil.post(channel.getApiUrl(), headers, mapper.writeValueAsString(body), "SMS-http");
        if (!res.isOk()) return SmsSendResult.fail("网关返回 " + res.getStatus());
        return SmsSendResult.ok();
      } catch (Exception e) {
        // 外呼失败由 HttpClientUtil 打完整堆栈，此处补充业务上下文
        log.error("[SMS] http 渠道发送异常 mobile={}", mobile, e);
        return SmsSendResult.fail(String.valueOf(e.getMessage()));
      }
    }
  }

  // ========== aliyun：Dysmsapi V3（ACS3-HMAC-SHA256） ==========
  // 渠道字段：apiKey=AccessKeyId，apiSecret=AccessKeySecret，signature=短信签名；模板 apiTemplateId=TemplateCode
  private class AliyunSender implements SmsSender {
    private static final String HOST = "dysmsapi.aliyuncs.com";
    private static final String VERSION = "2017-05-25";

    @Override
    public SmsSendResult send(SmsChannel channel, String mobile, String content, String apiTemplateId, Map<String, Object> params) {
      if (isBlank(channel.getApiKey()) || isBlank(channel.getApiSecret())) return SmsSendResult.fail("aliyun 渠道未配置 apiKey/apiSecret");
      if (isBlank(channel.getSignature())) return SmsSendResult.fail("aliyun 渠道未配置短信签名");
      try {
        // 1. 业务参数（key 升序），RPC 接口 query 拼 URL、body 为空
        TreeMap<String, String> query = new TreeMap<>();
        query.put("PhoneNumbers", mobile);
        query.put("SignName", channel.getSignature());
        query.put("TemplateCode", apiTemplateId);
        query.put("TemplateParam", mapper.writeValueAsString(params == null ? Map.of() : params));
        List<String> pairs = new ArrayList<>();
        for (Map.Entry<String, String> e : query.entrySet()) pairs.add(SignUtil.percentCode(e.getKey()) + "=" + SignUtil.percentCode(e.getValue()));
        String canonicalQuery = String.join("&", pairs);

        // 2. 空请求体哈希
        String hashedPayload = SignUtil.sha256Hex("");

        // 3. 规范化请求头（host + x-acs-*）
        String date = DateTimeFormatter.ofPattern("yyyy-MM-dd'T'HH:mm:ss'Z'").withZone(ZoneOffset.UTC).format(Instant.now());
        TreeMap<String, String> headers = new TreeMap<>();
        headers.put("host", HOST);
        headers.put("x-acs-version", VERSION);
        headers.put("x-acs-action", "SendSms");
        headers.put("x-acs-date", date);
        headers.put("x-acs-signature-nonce", UUID.randomUUID().toString());
        headers.put("x-acs-content-sha256", hashedPayload);
        StringBuilder canonicalHeaders = new StringBuilder();
        for (Map.Entry<String, String> e : headers.entrySet()) canonicalHeaders.append(e.getKey()).append(':').append(e.getValue().trim()).append('\n');
        String signedHeaders = String.join(";", headers.keySet());

        // 4. 计算 Authorization 签名
        String canonicalRequest = String.join("\n", "POST", "/", canonicalQuery, canonicalHeaders.toString(), signedHeaders, hashedPayload);
        String stringToSign = "ACS3-HMAC-SHA256\n" + SignUtil.sha256Hex(canonicalRequest);
        String signature = SignUtil.toHex(SignUtil.hmac256(channel.getApiSecret(), stringToSign));
        String authorization = "ACS3-HMAC-SHA256 Credential=" + channel.getApiKey()
            + ", SignedHeaders=" + signedHeaders + ", Signature=" + signature;

        // 5. 发起请求（签名相关 x-acs-* 头 + Authorization，空请求体）
        Map<String, String> reqHeaders = new LinkedHashMap<>(headers);
        reqHeaders.put("Authorization", authorization);
        HttpClientUtil.HttpResult res = HttpClientUtil.post("https://" + HOST + "/?" + canonicalQuery, reqHeaders, "", "SMS-aliyun");
        JsonNode data = parseJson(res.getBody());
        if ("OK".equals(text(data, "Code"))) return SmsSendResult.ok();
        String codeMsg = text(data, "Code");
        return SmsSendResult.fail((isBlank(codeMsg) ? String.valueOf(res.getStatus()) : codeMsg) + ": "
            + (isBlank(text(data, "Message")) ? "阿里云短信发送失败" : text(data, "Message")));
      } catch (Exception e) {
        // 外呼失败由 HttpClientUtil 打完整堆栈，此处补充业务上下文
        log.error("[SMS] aliyun 渠道发送异常 mobile={}", mobile, e);
        return SmsSendResult.fail(String.valueOf(e.getMessage()));
      }
    }
  }

  // ========== tencent：SmsV3（TC3-HMAC-SHA256） ==========
  // 渠道字段：apiKey="secretId sdkAppId"，apiSecret=SecretKey，signature=SignName；模板 apiTemplateId=TemplateId
  private class TencentSender implements SmsSender {
    private static final String HOST = "sms.tencentcloudapi.com";
    private static final String VERSION = "2021-01-11";
    private static final String REGION = "ap-guangzhou";

    @Override
    public SmsSendResult send(SmsChannel channel, String mobile, String content, String apiTemplateId, Map<String, Object> params) {
      String[] parts = (channel.getApiKey() == null ? "" : channel.getApiKey().trim()).split("\\s+");
      String secretId = parts.length > 0 ? parts[0] : "";
      String sdkAppId = parts.length > 1 ? parts[1] : "";
      if (isBlank(secretId) || isBlank(sdkAppId)) return SmsSendResult.fail("tencent 渠道 apiKey 需配置为 \"secretId sdkAppId\"");
      if (isBlank(channel.getApiSecret())) return SmsSendResult.fail("tencent 渠道未配置 apiSecret");
      try {
        // 1. 请求体（TemplateParamSet 按参数值顺序）
        String action = "SendSms";
        List<String> paramValues = new ArrayList<>();
        if (params != null) for (Object v : params.values()) paramValues.add(String.valueOf(v));
        Map<String, Object> body = new HashMap<>();
        body.put("PhoneNumberSet", List.of(mobile));
        body.put("SmsSdkAppId", sdkAppId);
        body.put("SignName", channel.getSignature());
        body.put("TemplateId", apiTemplateId);
        body.put("TemplateParamSet", paramValues);
        String bodyJson = mapper.writeValueAsString(body);

        // 2. 规范化请求与签名
        long timestamp = Instant.now().getEpochSecond();
        String date = DateTimeFormatter.ofPattern("yyyy-MM-dd").withZone(ZoneOffset.UTC).format(Instant.ofEpochSecond(timestamp));
        String canonicalHeaders = "content-type:application/json; charset=utf-8\nhost:" + HOST + "\nx-tc-action:" + action.toLowerCase() + "\n";
        String signedHeaders = "content-type;host;x-tc-action";
        String canonicalRequest = String.join("\n", "POST", "/", "", canonicalHeaders, signedHeaders, SignUtil.sha256Hex(bodyJson));
        String credentialScope = date + "/sms/tc3_request";
        String stringToSign = "TC3-HMAC-SHA256\n" + timestamp + "\n" + credentialScope + "\n" + SignUtil.sha256Hex(canonicalRequest);

        byte[] secretDate = SignUtil.hmac256("TC3" + channel.getApiSecret(), date);
        byte[] secretService = SignUtil.hmac256(secretDate, "sms");
        byte[] secretSigning = SignUtil.hmac256(secretService, "tc3_request");
        String signature = SignUtil.toHex(SignUtil.hmac256(secretSigning, stringToSign));

        // 3. 发起请求
        String authorization = "TC3-HMAC-SHA256 Credential=" + secretId + "/" + credentialScope
            + ", SignedHeaders=" + signedHeaders + ", Signature=" + signature;
        Map<String, String> headers = new LinkedHashMap<>();
        headers.put("Content-Type", "application/json; charset=utf-8");
        headers.put("Host", HOST);
        headers.put("X-TC-Action", action);
        headers.put("X-TC-Timestamp", String.valueOf(timestamp));
        headers.put("X-TC-Version", VERSION);
        headers.put("X-TC-Region", REGION);
        headers.put("Authorization", authorization);
        HttpClientUtil.HttpResult res = HttpClientUtil.post("https://" + HOST, headers, bodyJson, "SMS-tencent");
        JsonNode response = parseJson(res.getBody()).path("Response");
        if (response.has("Error")) return SmsSendResult.fail(text(response.path("Error"), "Code") + ": " + text(response.path("Error"), "Message"));
        JsonNode sendStatus = response.path("SendStatusSet").path(0);
        if (!sendStatus.isMissingNode() && "Ok".equals(text(sendStatus, "Code"))) return SmsSendResult.ok();
        if (!sendStatus.isMissingNode()) return SmsSendResult.fail(text(sendStatus, "Code") + ": " + text(sendStatus, "Message"));
        return SmsSendResult.fail("腾讯云短信发送失败");
      } catch (Exception e) {
        // 外呼失败由 HttpClientUtil 打完整堆栈，此处补充业务上下文
        log.error("[SMS] tencent 渠道发送异常 mobile={}", mobile, e);
        return SmsSendResult.fail(String.valueOf(e.getMessage()));
      }
    }
  }

  // ========== 未实现渠道 ==========

  private static class UnsupportedSender implements SmsSender {
    private final String code;

    UnsupportedSender(String code) {
      this.code = code;
    }

    @Override
    public SmsSendResult send(SmsChannel channel, String mobile, String content, String apiTemplateId, Map<String, Object> params) {
      return SmsSendResult.fail("短信渠道[" + code + "]暂未实现，请使用 debug/http/aliyun/tencent 或扩展 SmsSenderFactory");
    }
  }

  // ========== 内部工具 ==========

  private JsonNode parseJson(String body) {
    try {
      return mapper.readTree(body == null ? "{}" : body);
    } catch (Exception e) {
      return mapper.createObjectNode();
    }
  }

  private static String text(JsonNode node, String field) {
    JsonNode v = node.path(field);
    return v.isMissingNode() || v.isNull() ? "" : v.asText();
  }

  private static boolean isBlank(String s) {
    return s == null || s.isEmpty();
  }
}
