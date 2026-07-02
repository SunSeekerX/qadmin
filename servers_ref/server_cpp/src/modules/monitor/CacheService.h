// 缓存监控服务 — 逐字对齐 NestJS mon_cache.constant + mon_cache.service
// cacheList 固定分类(完整 key 前缀段)：qadmin:captcha / qadmin:admin:{token,...,login_attempts} / qadmin:sys:{config,dict}
// 故意排除运行态协同 key（qadmin:workers / qadmin:worker:* / qadmin:lock:* / qadmin:admin:repeat:*），清了破坏系统
// getKeys/clearCacheName 按 `${cacheName}:*` SCAN（禁 KEYS）；getValue 按 string/hash/set 类型取
// clearCacheAll 只清 admin/captcha/sys 三前缀，排除 workers/lock 运行态（对齐 Go ClearCacheAll）
// 安全边界：cacheName 必须白名单，cacheKey 必须落在某白名单前缀下，否则 FORBIDDEN（防越权读/删任意 key）

#pragma once

#include <json/json.h>

#include <string>
#include <utility>
#include <vector>

class CacheService {
 public:
  // 缓存名称列表 [{cacheName,remark}]
  static Json::Value getNames();
  // redis 信息（缓存监控仪表盘）：DBSIZE + 命中统计 + INFO 解析
  static Json::Value getRedisInfo();
  // 指定缓存名下键名列表（SCAN cacheName:*）
  static Json::Value getKeys(const std::string& cacheName, const std::string& lang);
  // 指定键的缓存内容（按类型取值）
  static Json::Value getValue(const std::string& cacheName, const std::string& cacheKey, const std::string& lang);
  // 清理指定缓存名（SCAN + 批量 DEL）
  static void clearCacheName(const std::string& cacheName, const std::string& lang);
  // 清理指定键
  static void clearCacheKey(const std::string& cacheKey, const std::string& lang);
  // 清理全部缓存（只清白名单类别，排除运行态 key）
  static void clearCacheAll();
};
