// 数据库浏览服务 — 对齐 NestJS mon_database.service / server_php DatabaseService
// 纯 raw SQL，无 ORM 关系。唯一注入面：表名/列名不能绑参，先 ^[a-zA-Z0-9_]+$ 正则 + information_schema 存在性校验
//   后反引号拼接；过滤值经 DbUtil::quote 转义内联。任何错误抛 ApiException（HTTP200 code500）
// 控制器层用 @RequiresRoles('admin')：行浏览=全库读（含凭据表），锁超管

#pragma once

#include <drogon/HttpRequest.h>
#include <json/json.h>

#include <string>

class DatabaseService {
 public:
  static Json::Value listTables();
  static Json::Value getColumns(const std::string& tableName, const std::string& lang);
  static Json::Value getIndexes(const std::string& tableName, const std::string& lang);
  // 分页 + 可选过滤/排序 → {rows,total,columns}
  static Json::Value getTableData(const std::string& tableName, const std::string& filterColumn,
                                  const std::string& filterValue, const std::string& filterMode,
                                  const std::string& orderByColumn, const std::string& isAsc, long pageNum,
                                  long pageSize, const std::string& lang);
  static Json::Value getCreateSql(const std::string& tableName, const std::string& lang);
};
