package com.qadmin.modules.monitor;

import java.util.LinkedHashMap;
import java.util.Map;

import com.qadmin.common.DataObj;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.common.anno.RequiresRoles;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;

// 性能诊断管理端（JWT + admin 角色）：后台 UI 用，对齐 NestJS MonDiagnosticsController
// AI 走 /monitor/diag/*（独立 diag key 认证），两套通道并存互不影响；返回值经 GlobalResponseAdvice 包成 {code,msg,data}
// 注：本端 AuthInterceptor 只读方法级注解，权限/角色逐方法标注（NestJS 是类级 perms + 方法级 role，语义等价）
@RestController
@RequestMapping("monitor")
public class DiagnosticsController {

  private final DiagnosticsService diagnostics;
  private final DiagProfileBusService profileBus;

  public DiagnosticsController(DiagnosticsService diagnostics, DiagProfileBusService profileBus) {
    this.diagnostics = diagnostics;
    this.profileBus = profileBus;
  }

  // CPU 采样分析（JFR，阻塞 seconds 秒后返回）；worker 指定采样目标进程，all=全部可采 worker
  @GetMapping("/diagnostics/cpu-profile")
  @RequiresPermissions("monitor:diagnostics:list")
  @RequiresRoles("admin")
  public DataObj<?> runCpuProfile(@RequestParam(required = false) String seconds,
                                  @RequestParam(required = false) String top,
                                  @RequestParam(required = false) String format,
                                  @RequestParam(required = false) String worker) {
    int sec = clamp(seconds, 10, 1, 60);
    int topN = clamp(top, 30, 1, 200);
    return DataObj.create(profileBus.dispatch(worker, sec, topN, "raw".equals(format)));
  }

  // 在线 worker 列表（供采样选择目标进程）
  @GetMapping("/diagnostics/workers")
  @RequiresPermissions("monitor:diagnostics:list")
  @RequiresRoles("admin")
  public DataObj<?> listWorkers() {
    return DataObj.create(profileBus.listWorkers());
  }

  // 实时运行指标（1 秒窗口实测 CPU%/内存/uptime）
  @GetMapping("/diagnostics/realtime")
  @RequiresPermissions("monitor:diagnostics:list")
  @RequiresRoles("admin")
  public DataObj<?> getRealtimeStats() {
    return DataObj.create(diagnostics.getRealtimeStats());
  }

  // AI 综合诊断报告（与 /monitor/diag/report 同款）
  @GetMapping("/diagnostics/report")
  @RequiresPermissions("monitor:diagnostics:list")
  @RequiresRoles("admin")
  public DataObj<?> getReport() {
    return DataObj.create(diagnostics.getAiReport());
  }

  // 获取 AI 诊断 Key（密钥敏感，锁定超管）
  @GetMapping("/diagnostics/diag-key")
  @RequiresPermissions("monitor:diagnostics:list")
  @RequiresRoles("admin")
  public DataObj<?> getDiagKey() {
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("key", diagnostics.getDiagKey());
    return DataObj.create(result);
  }

  // 生成/重置 AI 诊断 Key（密钥敏感，锁定超管）
  @PostMapping("/diagnostics/diag-key/regenerate")
  @RequiresPermissions("monitor:diagnostics:list")
  @RequiresRoles("admin")
  public DataObj<?> regenerateDiagKey() {
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("key", diagnostics.regenerateDiagKey());
    return DataObj.create(result);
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
