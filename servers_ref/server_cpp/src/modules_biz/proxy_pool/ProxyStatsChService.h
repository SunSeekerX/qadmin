// 代理池 ClickHouse 统计查询 — 对齐 NestJS proxy_stats_ch.service.ts（查询段）
// 弱依赖：CH 不可用时 ClickHouseClient 抛 ApiException(503)，控制器透传降级（不阻塞业务）
// 时间范围/分桶为代码内固定映射（无注入面）；proxyId/contextKey/switchSource 一律 {name:Type} 绑参
// 写入段（insertRequestLogs/insertSwitchLogs）NestJS 由代理转发热路径调用；cpp 无转发热路径，不实现写入（见 knownGap）

#pragma once

#include <json/json.h>

#include <string>
#include "modules_biz/proxy_pool/ProxyTenant.h"

namespace ProxyStatsChService {

// 统计仪表盘：{errorStats:{byProxy,byContext}, latencyTrend, trafficDist, summary}
Json::Value queryDashboard(const std::string& timeRange, const ProxyTenant& tenant);

// 单代理延迟趋势（contextKey 可选过滤）
Json::Value queryLatencyTrend(long proxyId, const std::string& timeRange, const std::string& contextKey, const ProxyTenant& tenant);

// 单代理 per-context 历史统计
Json::Value queryContextHistory(long proxyId, const std::string& timeRange, const ProxyTenant& tenant);

// 代理切换日志：{rows,total}
Json::Value querySwitchLogs(long proxyId, bool hasProxyId, const std::string& switchSource,
                            const std::string& contextKey, long limit, long offset, const ProxyTenant& tenant);

}  // namespace ProxyStatsChService
