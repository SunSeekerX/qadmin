#include "modules_biz/proxy_pool/ProxyStatsChService.h"

#include <map>
#include <string>

#include "shared/ClickHouseClient.h"

namespace {
std::vector<Json::Value> query(std::string sql, const ProxyTenant& tenant,
                              std::map<std::string, std::string> params = {}) {
  if (Env::get().tenantEnable && tenant.id) {
    sql.insert(sql.find("WHERE ") + 6, "tenant_id = {tenantId:UInt32} AND ");
    params["tenantId"] = std::to_string(*tenant.id);
  }
  return ClickHouseClient::query(sql, params);
}
// 时间范围 → ClickHouse INTERVAL 片段（固定映射，无注入面，对齐 NestJS resolveTimeRange）
std::string resolveTimeRange(const std::string& timeRange) {
  if (timeRange == "6h") return "6 HOUR";
  if (timeRange == "24h") return "24 HOUR";
  if (timeRange == "7d") return "7 DAY";
  if (timeRange == "30d") return "30 DAY";
  return "1 HOUR";
}

// 时间分桶（1h/6h → 分钟, 24h → 5分钟, 7d/30d → 小时，对齐 NestJS resolveTimeBucket）
std::string resolveTimeBucket(const std::string& timeRange) {
  if (timeRange == "7d" || timeRange == "30d") return "toStartOfHour(event_time)";
  if (timeRange == "24h") return "toStartOfFiveMinutes(event_time)";
  return "toStartOfMinute(event_time)";
}

// CH 行数组 → JSON array
Json::Value rowsToArray(const std::vector<Json::Value>& rows) {
  Json::Value arr(Json::arrayValue);
  for (const auto& r : rows) arr.append(r);
  return arr;
}

Json::Value queryErrorStats(const std::string& interval, const ProxyTenant& tenant) {
  // interval 来自固定映射，直接内联；success/分组无外部输入
  auto byProxy = query(
      "SELECT proxy_id, error_type, count() AS cnt FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL " +
      interval + " AND success = 0 GROUP BY proxy_id, error_type ORDER BY proxy_id", tenant);
  auto byContext = query(
      "SELECT context_key, error_type, count() AS cnt FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL " +
      interval + " AND success = 0 GROUP BY context_key, error_type ORDER BY context_key", tenant);
  Json::Value out(Json::objectValue);
  out["byProxy"] = rowsToArray(byProxy);
  out["byContext"] = rowsToArray(byContext);
  return out;
}

Json::Value queryLatencyTrendGlobal(const std::string& interval, const std::string& timeRange, const ProxyTenant& tenant) {
  std::string bucket = resolveTimeBucket(timeRange);
  auto rows = query(
      "SELECT " + bucket +
      " AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, "
      "quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors "
      "FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL " +
      interval + " GROUP BY minute ORDER BY minute", tenant);
  return rowsToArray(rows);
}

Json::Value queryTrafficDist(const std::string& interval, const ProxyTenant& tenant) {
  auto rows = query(
      "SELECT proxy_id, count() AS requests FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL " +
      interval + " GROUP BY proxy_id ORDER BY requests DESC", tenant);
  return rowsToArray(rows);
}

Json::Value querySummary(const std::string& interval, const ProxyTenant& tenant) {
  auto rows = query(
      "SELECT count() AS total, countIf(success = 1) AS success, avg(latency_ms) AS avg_latency "
      "FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL " +
      interval, tenant);
  if (!rows.empty()) return rows[0];
  Json::Value def(Json::objectValue);
  def["total"] = "0";
  def["success"] = "0";
  def["avg_latency"] = "0";
  return def;
}
}  // namespace

namespace ProxyStatsChService {

Json::Value queryDashboard(const std::string& timeRange, const ProxyTenant& tenant) {
  std::string interval = resolveTimeRange(timeRange);
  Json::Value out(Json::objectValue);
  out["errorStats"] = queryErrorStats(interval, tenant);
  out["latencyTrend"] = queryLatencyTrendGlobal(interval, timeRange, tenant);
  out["trafficDist"] = queryTrafficDist(interval, tenant);
  out["summary"] = querySummary(interval, tenant);
  return out;
}

Json::Value queryLatencyTrend(long proxyId, const std::string& timeRange, const std::string& contextKey, const ProxyTenant& tenant) {
  std::string interval = resolveTimeRange(timeRange);
  std::string bucket = resolveTimeBucket(timeRange);
  std::map<std::string, std::string> params;
  params["proxyId"] = std::to_string(proxyId);
  std::string ctxFilter;
  if (!contextKey.empty()) {
    ctxFilter = " AND context_key = {contextKey:String}";
    params["contextKey"] = contextKey;
  }
  auto rows = query(
      "SELECT " + bucket +
          " AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, "
          "quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors "
          "FROM biz_proxy_request_log WHERE proxy_id = {proxyId:UInt32} AND event_time >= now() - INTERVAL " +
          interval + ctxFilter + " GROUP BY minute ORDER BY minute",
      tenant, params);
  return rowsToArray(rows);
}

Json::Value queryContextHistory(long proxyId, const std::string& timeRange, const ProxyTenant& tenant) {
  std::string interval = resolveTimeRange(timeRange);
  std::map<std::string, std::string> params;
  params["proxyId"] = std::to_string(proxyId);
  auto rows = query(
      "SELECT context_key, count() AS requests, countIf(success = 1) / count() AS success_rate, "
      "avg(latency_ms) AS avg_latency, countIf(success = 0) AS errors "
      "FROM biz_proxy_request_log WHERE proxy_id = {proxyId:UInt32} AND event_time >= now() - INTERVAL " +
          interval + " GROUP BY context_key",
      tenant, params);
  return rowsToArray(rows);
}

Json::Value querySwitchLogs(long proxyId, bool hasProxyId, const std::string& switchSource,
                            const std::string& contextKey, long limit, long offset, const ProxyTenant& tenant) {
  std::string where = "1 = 1";
  std::map<std::string, std::string> params;
  params["limit"] = std::to_string(limit);
  params["offset"] = std::to_string(offset);
  if (hasProxyId) {
    where += " AND (proxy_id_from = {proxyId:UInt32} OR proxy_id_to = {proxyId:UInt32})";
    params["proxyId"] = std::to_string(proxyId);
  }
  if (!switchSource.empty()) {
    where += " AND switch_source = {switchSource:String}";
    params["switchSource"] = switchSource;
  }
  if (!contextKey.empty()) {
    where += " AND context_key = {contextKey:String}";
    params["contextKey"] = contextKey;
  }
  auto rows = query(
      "SELECT event_time, proxy_id_from, proxy_id_to, context_key, switch_source, channel_id, channel_key_id, "
      "reason, detail FROM biz_proxy_switch_log WHERE " +
          where + " ORDER BY event_time DESC LIMIT {limit:UInt32} OFFSET {offset:UInt32}",
      tenant, params);
  auto countRows = query(
      "SELECT count() AS cnt FROM biz_proxy_switch_log WHERE " + where, tenant, params);

  Json::Value out(Json::objectValue);
  out["rows"] = rowsToArray(rows);
  out["total"] = countRows.empty() ? 0 : static_cast<Json::Int64>(std::stoll(countRows[0]["cnt"].asString()));
  return out;
}

}  // namespace ProxyStatsChService
