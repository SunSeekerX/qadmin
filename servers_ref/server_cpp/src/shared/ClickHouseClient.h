// ClickHouse HTTP 客户端 — 对齐 NestJS shared/clickhouse.service + server_php ClickHouse
// 走 8123 HTTP 接口（Drogon HttpClient），零 native 依赖。CH 弱依赖：未就绪/查询失败/超时一律抛 ApiException(503)
//   不伪装空/0。就绪探测 SELECT 1；探活失败后 30s 才重探（单向恢复）
// 认证 X-ClickHouse-User/Key 头；库名走 URL database 参数；查询用 FORMAT JSONEachRow 逐行解析
// 参数化：SQL 内 {name:Type} 占位 + URL param_<name>=value（对齐 NestJS query_params / PHP param_ 拼装）

#pragma once

#include <json/json.h>

#include <map>
#include <string>
#include <vector>

namespace ClickHouseClient {

// 当前库（dev=qadmin_dev / prod=qadmin）
std::string database();

// 查询 → 行数组（每行 JSON 对象）。params 配合 SQL 内 {name:Type} 占位。失败/超时抛 ApiException(503)
std::vector<Json::Value> query(const std::string& sql, const std::map<std::string, std::string>& params = {});

// 执行 DDL/无返回命令。失败抛 ApiException(503)（execute-ddl 自行 try 收集错误）
void command(const std::string& sql);

}  // namespace ClickHouseClient
