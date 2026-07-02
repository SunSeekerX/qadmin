// 系统性能诊断服务 — 对齐 NestJS mon_diagnostics.service / server_php DiagnosticsService
// CPU 采样选择（与他端不同）：cpp 不在 PROFILEABLE_LANGS（仅 nestjs/go/rust），走结构化降级不实采
//   runCpuProfile 返回 {workerId,lang:cpp,pid,error:'cpp 暂不支持采样'}（HTTP200，保持请求-应答闭环）
// realtime：getrusage 差分实测 cpuPercent + /proc RSS；report：realtime + 进程指标 + redis 慢日志
// diag-key：存 sys_config(mon_diag_api_key)；公开通道鉴权 assertDiagKey（env 关→404，key 不符→401）

#pragma once

#include <json/json.h>

#include <string>

class DiagnosticsService {
 public:
  // 本进程「采样」（cpp 不支持，结构化降级；总线收指令时也调它写回）
  static Json::Value runCpuProfile(int seconds, int top, bool includeRaw);
  // 实时运行指标（1 秒窗口实测 CPU%）
  static Json::Value getRealtimeStats();
  // AI 综合诊断报告
  static Json::Value getAiReport();
  // Redis 慢日志
  static Json::Value getRedisSlowLog(int count);

  // 本 worker 标识（cpp_{hostname}_{pid}，与 WorkerRegistry 同构）
  static std::string selfWorkerId();

  // ===== diag-key =====
  static std::string getDiagKey();          // 无/空返回空串
  static std::string regenerateDiagKey();   // 生成/重置
  // 公开通道鉴权：env 关→404；key 缺失/不符→401
  static void assertDiagKey(const std::string& key, const std::string& lang);
};
