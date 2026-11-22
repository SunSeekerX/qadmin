// 代理池管理服务 — 行为对齐 NestJS proxy_pool.service.ts（raw SQL + Redis 运行态契约）
// 管理 CRUD（biz_proxy / biz_proxy_group / biz_proxy_group_rel）+ 传输/健康检查配置（biz_proxy_config）
// 写路径：MySQL → Redis(configs/groups/members) → INCR route:version → PUBLISH config-changed（跨后端路由表同步契约）
// JSON 列 transport_config / config_json 以字符串原样读写；sanitize 去 null 字段
//
// 注：cpp 为参考后端，无代理请求热路径，故不实现内存加权路由引擎（alias table/滑动窗口/动态权重/熔断器）；
//     仅维护 Redis 侧路由配置 + 版本广播（其他后端据此重建路由表）。见 knownGap。

#pragma once

#include <json/json.h>

#include <string>
#include <vector>

#include "modules_biz/proxy_pool/ProxyTenant.h"

class ProxyPoolService {
 public:
  explicit ProxyPoolService(ProxyTenant tenant = ProxyTenant{}) : tenant_(std::move(tenant)) {}
  // ===== 初始化数据（代理+分组+关联+健康检查配置+传输配置）=====
  Json::Value getInitData();

  // ===== 代理 CRUD =====
  Json::Value list(const std::string& name, int status, bool hasStatus, int isHealthy, bool hasHealthy, int groupId,
                   bool hasGroup, long pageNum, long pageSize);
  Json::Value findById(long id);  // 不存在返回 null
  Json::Value create(const Json::Value& body, const std::string& userName);
  Json::Value createMany(const Json::Value& items, const std::string& userName);
  void update(long id, const Json::Value& body, const std::string& userName);
  void deleteOne(long id);
  void deleteMany(const std::vector<long>& ids);

  // ===== 分组管理 =====
  Json::Value listGroups();
  Json::Value createGroup(const Json::Value& body, const std::string& userName);
  void updateGroup(long id, const Json::Value& body, const std::string& userName);
  void deleteGroup(long id);

  // ===== 代理-分组关联 =====
  std::vector<long> getProxyGroupIds(long proxyId);
  Json::Value batchGetProxyGroups(const std::vector<long>& proxyIds);
  void setProxyGroups(long proxyId, const std::vector<long>& groupIds);

  // ===== 传输层配置（全局默认，biz_proxy_config config_key='transport'）=====
  Json::Value getTransportConfig();
  Json::Value updateTransportConfig(const Json::Value& partial);

  // ===== 健康检查配置（biz_proxy_config config_key='health_check'）=====
  Json::Value getHealthCheckConfig();
  Json::Value updateHealthCheckConfig(const Json::Value& partial);

  // ===== 路由表调试 =====
  Json::Value getRouteStats();

  // ===== Redis 路由契约 =====
  // 写后调用：INCR route:version + PUBLISH config-changed（其他后端据此重建路由表）
  void publishConfigChanged();
  // 启动 seed：Redis configs 为空时从 MySQL 种子（seed-if-absent，HSETNX 不覆盖）
  void seedRedisIfAbsent();
  // 单代理配置同步到 Redis configs Hash
  void syncProxyToRedis(long id);

 private:
  const ProxyTenant tenant_;
  void requireProxyIds(const std::vector<long>& ids);
  void requireGroup(long id);
  void validateReferences(const Json::Value& body);
  void validateTransport(const Json::Value& transport);
  // 去 transport_config 的 null 字段；空对象返回空串（写 NULL）
  std::string sanitizeTransportConfigJson(const Json::Value& tc);
  // 代理实体行 → ProxyStaticConfig JSON（Redis configs 用，逐字对齐跨后端字段名）
  Json::Value buildStaticConfig(long id);
};
