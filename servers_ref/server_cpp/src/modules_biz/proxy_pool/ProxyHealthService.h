// 代理健康检查服务 — 行为对齐 NestJS proxy_health.service.ts
// 健康状态机（biz_proxy）：healthy → 重置 failures + is_healthy=1；unhealthy → failures+1，连续 >=3 才 is_healthy=0
// 状态变化后写 Redis configs Hash + publish config-changed（跨后端路由同步）
// 健康检查历史：Redis List（最多 50 条，7 天 TTL，LPUSH/LTRIM/EXPIRE）
// 全量检查：leader election 锁（health_check_lock，唯一 token，finally compare-and-del）
//
// 探测方式：cpp 侧无法通过任意 proxy 隧道发 HTTP（Drogon HttpClient 不支持上游代理），
//           退化为对代理 host:port 的 TCP 连通性探测（reachable 即 healthy）。完整上游质量检测见 knownGap。

#pragma once

#include <json/json.h>

#include <string>
#include <vector>
#include "modules_biz/proxy_pool/ProxyTenant.h"

class ProxyPoolService;

class ProxyHealthService {
 public:
  explicit ProxyHealthService(ProxyPoolService* pool, ProxyTenant tenant = ProxyTenant{})
      : pool_(pool), tenant_(std::move(tenant)) {}

  // 单代理健康检查（不存在抛 NOT_FOUND）
  Json::Value checkProxyById(long proxyId);
  // 代理质量检测（对齐 NestJS checkProxyQuality 的结果 shape + 前端渲染合同）——诚实降级：cpp 的 Drogon HttpClient
  // 不支持上游代理隧道，无法经隧道发 HTTP 测上游可达性/取出口 IP，故不做检测、不伪造分数；对齐 server_c 形态：
  // 5 个已知 target 全 status=fail + grade=F，不支持说明写在 message（前端只认 pass/warn/fail + A-F，故不能用 skip/N/A）
  Json::Value checkProxyQuality(long proxyId);
  // 全量健康检查（leader 锁，已在进行返回 false）
  bool tryManualCheckAll();
  // 定时全量检查（cron tick 调用；cronEnabled=false 时跳过）
  void cronCheckAllProxies();
  // 批量检查 URL（不需先建代理）
  Json::Value checkProxyUrls(const std::vector<std::string>& urls);

  // 健康检查历史
  Json::Value getHealthHistory(long proxyId);
  void clearHealthHistory(long proxyId);

 private:
  ProxyPoolService* pool_;
  const ProxyTenant tenant_;
  // 对代理 url 的 TCP 连通性探测，返回 {healthy, latencyMs, error}
  bool probeProxy(const std::string& url, long& latencyMs, std::string& err);
  // 健康状态变更（healthy 状态机 + Redis + publish）
  void onHealthChanged(long proxyId, bool healthy);
  // 记录健康检查历史到 Redis List
  void recordHealthCheck(long proxyId, bool healthy, long latencyMs, const std::string& err, const std::string& url);
  // 全量检查实现（锁内调用）
  void checkAllProxies(bool cronOnly = false);
};
