// 租户套餐服务 — 行为对齐 NestJS sys_tenant_package.service.ts（raw SQL，软删 del_flag）
// menu_ids 是 JSON 数组列；套餐菜单变更级联更新该套餐下所有租户角色（通过 onMenuChange 回调，依赖方向单向）
// 删除前校验无租户在用（countInUse 回调），防悬空 package_id

#pragma once

#include <functional>
#include <json/json.h>

#include <string>
#include <vector>

class TenantPackageService {
 public:
  void addPackage(const Json::Value& body);
  // 编辑套餐；菜单变化时回调 onMenuChange(packageId, menuIds) 级联更新租户角色
  void updatePackage(const Json::Value& body,
                     const std::function<void(long, const std::vector<long>&)>& onMenuChange);
  Json::Value list(const std::string& name, const std::string& status, long skip, long take);
  // 启用套餐列表（下拉用，仅 packageId+name）
  Json::Value listEnabled();
  Json::Value findById(long packageId);
  // 校验套餐合法（存在/未停用），返回套餐菜单 id 列表（createTenant 用）；非法抛异常
  std::vector<long> validPackageMenuIds(long packageId);
  // 删除：删前校验无租户在用（countInUse 回调），软删 del_flag='2'
  void remove(const std::vector<long>& packageIds, const std::string& updateBy,
              const std::function<long(long)>& countInUse);

 private:
  bool existsByName(const std::string& name, long excludePackageId);
};
