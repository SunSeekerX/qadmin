// API 日志服务 — raw SQL，单例。逐行对齐 NestJS ApiLogService + server_php ApiLogService
// 日志表（api_access_log / api_error_log）按约定无 BaseEntity、无 tenant_id、无 update_time、无软删

#pragma once

#include <json/json.h>

#include <string>

class ApiLogService {
 public:
  static ApiLogService& instance();

  // 写访问日志（热路径，调用方 fire-and-forget）
  void addAccessLog(const Json::Value& row);
  // 写错误日志（热路径，调用方 fire-and-forget）
  void addErrorLog(const Json::Value& row);

  // 分页查询访问日志：requestUrl LIKE，userId 等值（仅 truthy），params 时间范围闭区间
  Json::Value accessList(const std::string& requestUrl, long userId, const std::string& beginTime,
                         const std::string& endTime, long skip, long take);
  // 分页查询错误日志：requestUrl LIKE，processStatus 等值
  Json::Value errorList(const std::string& requestUrl, const std::string& processStatus, long skip, long take);
  // 更新错误日志处理状态（1已处理 2已忽略）
  void updateErrorProcess(long id, const std::string& processStatus);
  // 清空访问日志（无条件 DELETE，非 TRUNCATE）
  void cleanAccess();

  // 删除某 UTC 时间点之前的访问日志，分批 LIMIT 1000，返回删除条数
  long cleanAccessBefore(const std::string& cutoffUtc);
  // 删除某 UTC 时间点之前的错误日志，分批 LIMIT 1000，返回删除条数
  long cleanErrorBefore(const std::string& cutoffUtc);

 private:
  ApiLogService() = default;
  // 分批删除过期日志：单批 1000 条循环到无更多。table 为内部常量表名（非用户输入）
  long deleteBefore(const std::string& table, const std::string& cutoffUtc);
};
