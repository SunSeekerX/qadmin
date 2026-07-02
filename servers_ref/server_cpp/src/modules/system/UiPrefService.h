// UI 偏好服务 — 行为对齐 NestJS sys_ui_pref.service.ts（raw SQL，单表 sys_ui_pref，user_id 唯一）
// 分页挡位偏好 {位置key: pageSize}，登录用户存 DB 跨设备生效；同一用户并发改偏好可忽略

#pragma once

#include <json/json.h>

#include <string>

class UiPrefService {
 public:
  // 读用户分页偏好映射 {位置key: pageSize}（无记录返回空对象）
  Json::Value getPagination(long userId);
  // 保存单个位置选择的 pageSize（读-改-写整张 JSON 映射）
  void setPagination(long userId, const std::string& key, long size);
  // 解析 config 的挡位 JSON 数组（正整数）；非法返回 null（前端用默认兜底）
  static Json::Value parsePageSizes(const std::string& configValue);
};
