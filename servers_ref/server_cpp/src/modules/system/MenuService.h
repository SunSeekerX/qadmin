// 菜单服务 — 行为对齐 NestJS sys_menu.service.ts（raw SQL，mpath 物化路径）
// 菜单非租户表（继承 BaseEntity 无 tenant_id），不做租户过滤
// 仅基座范围：未实现租户套餐菜单裁剪/停用祖先 not-exists 裁剪（见 README 已知缺口）

#pragma once

#include <json/json.h>

#include <optional>
#include <string>
#include <vector>

class MenuService {
 public:
  // 新增/编辑菜单：维护 mpath；编辑后失效相关用户登录态。body 含 menuId 即编辑
  void addOrUpdate(const Json::Value& body, const std::string& userName);
  // 列表（可选 menuName/status 过滤），raw 字段对齐 NestJS list
  Json::Value list(const std::string& menuName, const std::string& status);
  // 通过 id 查原始数据（findRawById）
  Json::Value findRawById(long menuId);
  // 排除自身及子树
  Json::Value outList(long menuId);
  // 菜单树 {id,label,parentId} → 嵌套
  Json::Value treeselect();
  // 角色已选菜单 id 列表（父子联动时排除父级）
  std::vector<long> getCheckedKeys(long roleId);
  // 是否有子菜单
  bool hasChildren(long menuId);
  // 删除菜单：解绑角色关联 + 失效相关用户登录态
  void remove(long menuId);

 private:
  std::optional<std::string> findMpathById(long menuId);
  std::vector<long> findUserIdsByMenuId(long menuId);
};
