// 租户服务 — 行为对齐 NestJS sys_tenant.service.ts（raw SQL，软删 del_flag）
// 平台级资源：控制器层 PlatformGuard 限系统租户(tenantId=0)访问；本服务不按请求租户过滤（按 tenantId 参数显式操作）
// createTenant：建租户 → 在新租户上下文建 tenant_admin 角色（关联套餐菜单）+ 管理员用户 → 回填 contact_user_id
// 套餐变更级联更新租户角色菜单（admin 角色取套餐全集，其他角色取交集）；会话失效交由各自变更点

#pragma once

#include <json/json.h>

#include <string>
#include <vector>

#include "modules/system/TenantPackageService.h"

class TenantService {
 public:
  // 系统租户编号（平台超管所在，validTenant 按 tenant_id 判定）
  static constexpr int kSystemTenantId = 0;
  // 系统套餐编号（NestJS SysTenant.PACKAGE_ID_SYSTEM=0，与系统租户号同值但语义不同）。
  // 「系统租户不可改/删」实际按 package_id == 此值判定，逐字对齐 NestJS（old.packageId === PACKAGE_ID_SYSTEM）
  static constexpr int kSystemPackageId = 0;

  Json::Value list(const std::string& name, const std::string& status, long skip, long take);
  Json::Value findById(long tenantId);
  // 登录租户校验（对齐 NestJS validTenant）：系统租户恒合法；否则校验存在/未停用/未过期，失败抛 bizError
  void validTenant(long tenantId, const std::string& lang);
  // 启用租户列表（登录下拉，公开，仅 tenantId+name）
  Json::Value getSimpleList();
  long getTenantIdByWebsite(const std::string& website);  // 无匹配返回 0
  long getTenantIdByName(const std::string& name);        // 无匹配返回 0

  long createTenant(const Json::Value& body, const std::string& createBy);  // 返回 tenantId
  void updateTenant(const Json::Value& body, const std::string& updateBy);
  void deleteTenant(const std::vector<long>& tenantIds, const std::string& updateBy);

  // 套餐菜单变更入口（供 package service 级联）：更新所有用该套餐的租户角色
  void onPackageMenuChange(long packageId, const std::vector<long>& menuIds);
  // 仍在用某套餐的租户数（删套餐前校验）
  long countByPackageId(long packageId);

 private:
  TenantPackageService packageService_;

  bool existsByName(const std::string& name, long excludeTenantId);
  bool existsByWebsite(const std::string& website, long excludeTenantId);
  // 级联更新某租户角色菜单（admin 角色=套餐全集，其他角色=交集）
  void updateTenantRoleMenu(long tenantId, const std::vector<long>& menuIds);
};
