// 参数配置服务 — 行为对齐 NestJS sys_config.service.ts（raw SQL，缓存读穿透 + 失效广播）
// 非租户表（继承 BaseEntity 无 tenant_id），不做租户过滤
// 写操作后 del 缓存 key → INCR qadmin:config:version + PUBLISH qadmin:config:refresh（跨后端 L1 失效）

#pragma once

#include <drogon/HttpRequest.h>
#include <json/json.h>

#include <string>
#include <vector>

class ConfigService {
 public:
  // 新增或编辑（body 含 configId 即编辑）；键名重复抛异常
  void addOrUpdate(const Json::Value& body, const std::string& userName);
  // 分页列表 → {rows,total}
  Json::Value list(const std::string& configName, const std::string& configKey, const std::string& configType,
                   long skip, long take);
  Json::Value findById(long configId);
  void remove(const std::vector<long>& configIds);
  // 按键名懒查询参数值并缓存回填（缓存读穿透）
  std::string lazyFindByConfigKey(const std::string& configKey);
  // 清缓存（SCAN 删 qadmin:sys:config:*）
  void refreshCache();

 private:
  // 校验键名是否已存在（excludeId 用于编辑时排除自身）
  bool existsByConfigKey(const std::string& configKey, long excludeConfigId);
  // INCR 版本号 + PUBLISH 广播
  void broadcastConfigChange();
};
