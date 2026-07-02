// 通用树构建 — 复刻 NestJS SharedService.handleTree（根=parentId 不在节点集合中的节点）
// 输入 {id,label,parentId} 行 → 输出嵌套 {id,label,children} JSON 数组（treeselect 用）

#pragma once

#include <json/json.h>

#include <map>
#include <set>
#include <vector>

namespace TreeBuilder {

struct Node {
  long id;
  std::string label;
  long parentId;  // 0 = 顶级
};

inline Json::Value adapt(long id, const std::string& label,
                         const std::map<long, std::vector<Node>>& childrenMap) {
  Json::Value vo(Json::objectValue);
  vo["id"] = static_cast<Json::Int64>(id);
  vo["label"] = label;
  auto it = childrenMap.find(id);
  if (it != childrenMap.end() && !it->second.empty()) {
    Json::Value children(Json::arrayValue);
    for (const auto& child : it->second) children.append(adapt(child.id, child.label, childrenMap));
    vo["children"] = children;
  }
  return vo;
}

inline Json::Value build(const std::vector<Node>& nodes) {
  std::map<long, std::vector<Node>> childrenMap;
  std::set<long> nodeIds;
  for (const auto& n : nodes) nodeIds.insert(n.id);
  for (const auto& n : nodes) childrenMap[n.parentId].push_back(n);

  Json::Value tree(Json::arrayValue);
  for (const auto& n : nodes)
    if (nodeIds.find(n.parentId) == nodeIds.end()) tree.append(adapt(n.id, n.label, childrenMap));
  return tree;
}

}  // namespace TreeBuilder
