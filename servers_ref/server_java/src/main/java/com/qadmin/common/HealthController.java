package com.qadmin.common;

import java.time.Instant;
import java.time.ZoneOffset;
import java.time.format.DateTimeFormatter;
import java.util.Map;

import com.qadmin.common.anno.Public;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.RestController;

// 根存活接口（不走前缀、不走鉴权），响应对齐三端：{code,msg,data:{serverTime}}
// @Keep 跳过统一包装，直接输出该结构；deploy 健康检查打 GET /
@RestController
@Public
@Keep
public class HealthController {

  private static final DateTimeFormatter ISO_MS =
      DateTimeFormatter.ofPattern("yyyy-MM-dd'T'HH:mm:ss.SSS'Z'").withZone(ZoneOffset.UTC);

  @GetMapping("/")
  public Map<String, Object> health() {
    return Map.of(
        "code", 200,
        "msg", "Ok",
        "data", Map.of("serverTime", ISO_MS.format(Instant.now())));
  }
}
