// ClickHouse 管理服务 — 对齐 NestJS mon_clickhouse.service / server_php ClickhouseService
// 弱依赖：CH 不可用时 ClickHouseClient 抛 ApiException(503)，控制器透传降级（不阻塞）
// 表名/列名唯一注入面：先 system.tables/columns 存在性校验，再反引号拼接；值一律 {name:Type} 绑参
// 基础查询完整实现：getTables/getColumns/getTableData/getCreateSql/getOverview/getDdlContent/getSchemaSnapshot
// schema-diff / execute-ddl 已实现：DDL 文件解析(ClickhouseDdl) + 库实际 schema 漂移比对 + 逐语句执行 + 自动补列

#pragma once

#include <json/json.h>

#include <string>

class ClickhouseService {
 public:
  static Json::Value getTables();
  static Json::Value getColumns(const std::string& tableName, const std::string& lang);
  static Json::Value getTableData(const std::string& tableName, const std::string& filterColumn,
                                  const std::string& filterValue, const std::string& filterMode,
                                  const std::string& orderByColumn, const std::string& isAsc, long pageNum,
                                  long pageSize, const std::string& lang);
  static Json::Value getCreateSql(const std::string& tableName, const std::string& lang);
  // dashboard 概览：CH 不可用返回 connected:false 槽位（内部 try 降级，不抛 503）
  static Json::Value getOverview();
  // DDL 文件内容（__DB__ 占位按当前库名替换）
  static Json::Value getDdlContent(const std::string& lang);
  static Json::Value getSchemaSnapshot();
  // schema-diff / execute-ddl：DDL 解析(ClickhouseDdl) + 漂移比对 + 逐语句执行 + 自动补列
  static Json::Value getSchemaDiff(const std::string& lang);
  static Json::Value executeDdl(const std::string& lang);
};
