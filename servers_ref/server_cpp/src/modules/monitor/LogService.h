// 日志管理服务 — 行为对齐 NestJS mon_log.service.ts（raw SQL）
// 操作日志 mon_oper_log / 登录日志 mon_logininfor：分页查询 + 删除(IN) + 清空
// 日期范围按业务时区转 UTC（TimeUtil），字符串值经 quote 转义防注入；导出走 controller 取全量行

#pragma once

#include <json/json.h>

#include <string>
#include <vector>

class LogService {
 public:
  // ===== 操作日志 =====
  Json::Value operLogList(const std::string& title, const std::string& operName, const std::string& businessType,
                          const std::string& status, const std::string& beginTime, const std::string& endTime,
                          const std::string& orderByColumn, const std::string& isAsc, long skip, long take);
  void deleteOperLog(const std::vector<long>& operLogIds);
  void cleanOperLog();

  // ===== 登录日志 =====
  Json::Value logininforList(const std::string& ipaddr, const std::string& userName, const std::string& status,
                             const std::string& beginTime, const std::string& endTime,
                             const std::string& orderByColumn, const std::string& isAsc, long skip, long take);
  void deleteLogininfor(const std::vector<long>& infoIds);
  void cleanLogininfor();

  // 写登录日志（对齐 NestJS addLogininfor）：status '0'成功/'1'失败；browser/os 从 UA 粗解析。
  // 非关键补充记录，失败打印堆栈后忽略，不影响登录主流程。
  void addLogininfor(const std::string& userName, const std::string& ip, const std::string& userAgent,
                     const std::string& status, const std::string& msg);
};
