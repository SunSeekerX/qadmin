package com.qadmin.common;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.regex.Pattern;

// 日志脱敏：按字段名 denylist 递归打码请求参数，防密码/第三方密钥写入操作日志、API 访问/错误日志
// 对齐 NestJS log_scrub.ts scrubSensitiveData：命中字段名即整值替换为掩码，返回新结构不改原始数据
public final class LogScrub {

  private LogScrub() {}

  // 命中即认为敏感：密码/密钥/令牌/盐/凭据等（对齐 NestJS SENSITIVE_FIELD_PATTERN）
  private static final Pattern SENSITIVE_FIELD = Pattern.compile(
      "pass|pwd|secret|token|apikey|accesskey|secretkey|privatekey|salt|credential|authorization",
      Pattern.CASE_INSENSITIVE);

  private static final String SCRUB_MASK = "***";

  // 递归克隆 Map/List 并打码，命中 denylist 的字段整值替换为掩码；其它值原样保留
  public static Object scrub(Object data) {
    if (data instanceof Map<?, ?> map) {
      Map<String, Object> result = new LinkedHashMap<>();
      for (Map.Entry<?, ?> e : map.entrySet()) {
        String key = String.valueOf(e.getKey());
        if (SENSITIVE_FIELD.matcher(key).find()) result.put(key, SCRUB_MASK);
        else result.put(key, scrub(e.getValue()));
      }
      return result;
    }
    if (data instanceof List<?> list) {
      List<Object> result = new ArrayList<>();
      for (Object item : list) result.add(scrub(item));
      return result;
    }
    return data;
  }
}
