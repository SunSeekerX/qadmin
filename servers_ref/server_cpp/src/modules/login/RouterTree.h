// 扁平菜单 → 前端路由树（纯函数，字节级复刻 NestJS getMenuList + createRouterTree / C# RouterBuilder）

#pragma once

#include <json/json.h>

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <vector>

// 菜单行（sys_menu 子集，路由树构建所需字段）
struct MenuRow {
  long menuId;
  long parentId;  // ifnull(parent_menu_id, 0)
  std::string menuName;
  int orderNum;
  std::string path;
  std::optional<std::string> component;
  std::optional<std::string> query;
  int isFrame;
  std::string menuType;  // M/C/F
  std::string visible;   // 0显示 1隐藏
  std::string status;    // 0正常 1停用
  std::optional<std::string> perms;
  std::string icon;
  std::string isCache;  // 0缓存 1不缓存
};

namespace RouterTree {

// 复刻 firstToUpper：去掉首个 '/'，trim；空→不设 name；否则整体小写后首字母大写
inline std::optional<std::string> firstToUpper(const std::string& pathStr) {
  std::string s = pathStr;
  auto slash = s.find('/');
  if (slash != std::string::npos) s.erase(slash, 1);
  // trim
  auto start = s.find_first_not_of(" \t");
  auto end = s.find_last_not_of(" \t");
  if (start == std::string::npos) return std::nullopt;
  s = s.substr(start, end - start + 1);
  if (s.empty()) return std::nullopt;
  std::string lower = s;
  std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
  lower[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(lower[0])));
  return lower;
}

inline Json::Value createRouter(const MenuRow& node,
                                const std::map<long, std::vector<MenuRow>>& byParent,
                                const std::string& effPath) {
  Json::Value vo(Json::objectValue);
  auto name = firstToUpper(effPath);
  if (name) vo["name"] = *name;
  vo["path"] = effPath;
  vo["hidden"] = node.visible != "0";  // visible=='0'?false:true

  Json::Value meta(Json::objectValue);
  meta["title"] = node.menuName;
  meta["icon"] = node.icon;
  meta["noCache"] = node.isCache != "0";  // isCache==0?false:true
  if (node.isFrame == 0 && node.component) meta["link"] = *node.component;
  else meta["link"] = Json::Value::null;
  vo["meta"] = meta;

  if (node.menuType == "M" && node.isFrame == 1) vo["redirect"] = "noRedirect";
  if (node.menuType == "M") {
    vo["component"] = effPath.find('/') != std::string::npos ? "Layout" : "ParentView";
    vo["alwaysShow"] = true;
  } else {
    if (node.component) vo["component"] = *node.component;
  }

  auto it = byParent.find(node.menuId);
  if (it != byParent.end() && !it->second.empty()) {
    Json::Value children(Json::arrayValue);
    for (const auto& child : it->second) children.append(createRouter(child, byParent, child.path));
    vo["children"] = children;
  }
  return vo;
}

// 顶层构建（对齐 NestJS getMenuList 顶层分支 + C# RouterBuilder.Build）
inline Json::Value build(std::vector<MenuRow> menus) {
  std::map<long, std::vector<MenuRow>> byParent;
  for (const auto& m : menus) byParent[m.parentId].push_back(m);
  for (auto& kv : byParent) {
    std::sort(kv.second.begin(), kv.second.end(),
              [](const MenuRow& a, const MenuRow& b) { return a.orderNum < b.orderNum; });
  }

  Json::Value result(Json::arrayValue);
  auto rootsIt = byParent.find(0);
  if (rootsIt == byParent.end()) return result;
  for (const auto& node : rootsIt->second) {
    if (node.menuType == "C") {
      // 顶级 C：包一层 Layout 壳，真实页面作为唯一子节点（保留原始相对 path）
      Json::Value shell(Json::objectValue);
      shell["path"] = "/";
      shell["hidden"] = false;
      shell["component"] = "Layout";
      Json::Value meta(Json::objectValue);
      meta["title"] = "";
      meta["icon"] = "";
      meta["noCache"] = true;
      meta["link"] = Json::Value::null;
      shell["meta"] = meta;
      Json::Value children(Json::arrayValue);
      children.append(createRouter(node, byParent, node.path));
      shell["children"] = children;
      result.append(shell);
    } else {
      // 顶级 M：path 先变 '/'+path 再过 createRouter
      result.append(createRouter(node, byParent, "/" + node.path));
    }
  }
  return result;
}

}  // namespace RouterTree
