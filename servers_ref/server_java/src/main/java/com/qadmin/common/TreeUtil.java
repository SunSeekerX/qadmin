package com.qadmin.common;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

// 构造树型结构（对齐 NestJS shared.service.ts handleTree）
// 输入扁平 Map 列表（每项含 id/parentId 字段），按 parentId 挂 children，返回根节点列表
// 顶层判定：parentId 在数据集中找不到对应 id 的即为根（与 NestJS 一致，根 parentId 通常为 0/null）
public final class TreeUtil {

  private TreeUtil() {}

  public static List<Map<String, Object>> handleTree(List<Map<String, Object>> data,
                                                     String idKey, String parentIdKey, String childrenKey) {
    Map<Object, List<Map<String, Object>>> childrenMap = new HashMap<>();
    Map<Object, Map<String, Object>> nodeIds = new HashMap<>();
    List<Map<String, Object>> tree = new ArrayList<>();

    for (Map<String, Object> d : data) {
      Object pid = d.get(parentIdKey);
      childrenMap.computeIfAbsent(pid, k -> new ArrayList<>()).add(d);
      nodeIds.put(d.get(idKey), d);
    }
    for (Map<String, Object> d : data) {
      Object pid = d.get(parentIdKey);
      if (!nodeIds.containsKey(pid)) tree.add(d);
    }
    for (Map<String, Object> t : tree) {
      adaptChildren(t, idKey, childrenKey, childrenMap);
    }
    return tree;
  }

  private static void adaptChildren(Map<String, Object> node, String idKey, String childrenKey,
                                    Map<Object, List<Map<String, Object>>> childrenMap) {
    List<Map<String, Object>> children = childrenMap.get(node.get(idKey));
    if (children != null) {
      node.put(childrenKey, children);
      for (Map<String, Object> c : children) adaptChildren(c, idKey, childrenKey, childrenMap);
    }
  }
}
