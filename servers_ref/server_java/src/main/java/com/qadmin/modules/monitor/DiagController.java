package com.qadmin.modules.monitor;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.qadmin.common.ApiException;
import com.qadmin.common.DataObj;
import com.qadmin.common.IpUtil;
import com.qadmin.common.anno.Public;
import com.qadmin.shared.RedisService;
import jakarta.servlet.http.HttpServletRequest;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.RequestHeader;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;

// AI 诊断接口（对齐 NestJS MonDiagController）：持 diag key 免登录访问。Key 走请求头 X-Diag-Key（不进 URL）
// 公开通道默认关闭（env MON_DIAG_PUBLIC_ENABLED=true 才开），未开时所有端点 404；已开但 Key 无效/未配置时 401
// 带 @Public 跳过 JWT 鉴权；鉴权改由 assertDiagKey 在每个端点显式校验；另按 IP 限流防刷（对齐 NestJS @Throttle）
@RestController
@RequestMapping("monitor/diag")
@Public
public class DiagController {

  private final DiagnosticsService diagnostics;
  private final RedisService redis;

  public DiagController(DiagnosticsService diagnostics, RedisService redis) {
    this.diagnostics = diagnostics;
    this.redis = redis;
  }

  // 按 IP + 端点 限流（60s 窗口），超限抛错。对齐 NestJS @Throttle 各端点限额
  private void throttle(HttpServletRequest request, String endpoint, int limit) {
    String ip = IpUtil.getReqIp(request);
    String key = "qadmin:admin:diag_throttle:" + endpoint + ":" + ip;
    Long count = redis.incr(key);
    if (count != null && count == 1L) redis.expire(key, java.time.Duration.ofSeconds(60));
    if (count != null && count > limit) throw new ApiException("操作过于频繁，请稍后再试", 429);
  }

  // 自描述入口：列出全部诊断端点
  @GetMapping("/index")
  public DataObj<?> index(@RequestHeader(value = "x-diag-key", required = false) String key, HttpServletRequest request) {
    throttle(request, "index", 30);
    diagnostics.assertDiagKey(key);
    List<Map<String, Object>> endpoints = new ArrayList<>();
    endpoints.add(endpoint("report", "综合诊断报告(JSON)：实时 CPU%、进程指标(内存/连接池/GC/线程)、Redis 慢查询。排查问题先看这个"));
    endpoints.add(endpoint("cpu-profile?seconds=10&top=30", "CPU 采样(JFR ExecutionSample，阻塞 seconds 秒后返回)：方法级自身耗时占比+类/行位置。seconds 1-60"));
    endpoints.add(endpoint("realtime", "1 秒窗口实测：真实 CPU%、processCpuLoad、内存、uptime"));
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("service", "qadmin 系统性能诊断接口（Java worker 进程内视角）");
    result.put("usage", "所有端点都在请求头带 X-Diag-Key:<诊断Key>。endpoints[].path 是相对本入口(index) URL 的同级端点名，把入口 URL 末段 index 替换成该 path 即为完整地址，勿自行猜测 /api 等前缀（前缀随部署而变）。多 worker 部署下请求随机落在某个 worker，响应中的 workerId 标识来源，重复请求可覆盖其他 worker");
    result.put("endpoints", endpoints);
    return DataObj.create(result);
  }

  // AI 综合诊断报告
  @GetMapping("/report")
  public DataObj<?> report(@RequestHeader(value = "x-diag-key", required = false) String key, HttpServletRequest request) {
    throttle(request, "report", 10);
    diagnostics.assertDiagKey(key);
    return DataObj.create(diagnostics.getAiReport());
  }

  // CPU 采样分析（本进程，JFR）
  @GetMapping("/cpu-profile")
  public DataObj<?> cpuProfile(@RequestHeader(value = "x-diag-key", required = false) String key,
                               @RequestParam(required = false) String seconds,
                               @RequestParam(required = false) String top,
                               @RequestParam(required = false) String format,
                               HttpServletRequest request) {
    throttle(request, "cpu-profile", 6);
    diagnostics.assertDiagKey(key);
    int sec = clamp(seconds, 10, 1, 60);
    int topN = clamp(top, 30, 1, 200);
    return DataObj.create(diagnostics.runCpuProfile(sec, topN, "raw".equals(format)));
  }

  // 实时运行指标(1 秒窗口实测)
  @GetMapping("/realtime")
  public DataObj<?> realtime(@RequestHeader(value = "x-diag-key", required = false) String key, HttpServletRequest request) {
    throttle(request, "realtime", 30);
    diagnostics.assertDiagKey(key);
    return DataObj.create(diagnostics.getRealtimeStats());
  }

  private Map<String, Object> endpoint(String path, String desc) {
    Map<String, Object> m = new LinkedHashMap<>();
    m.put("path", path);
    m.put("desc", desc);
    return m;
  }

  // 解析数值入参并夹取范围（parseInt 失败用默认值）
  private int clamp(String v, int def, int min, int max) {
    int n = def;
    if (v != null && !v.isEmpty()) {
      try {
        n = Integer.parseInt(v.trim());
      } catch (NumberFormatException ignored) {
      }
    }
    return Math.min(max, Math.max(min, n));
  }
}
