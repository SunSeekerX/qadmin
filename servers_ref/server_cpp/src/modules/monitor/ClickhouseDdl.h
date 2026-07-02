// ClickHouse DDL 解析 + schema 漂移比对 — 行为对齐 NestJS mon_clickhouse.service.ts 的解析工具函数段
// 纯函数：输入 DDL 文本 / 实际库 schema，输出期望表结构与 diff。无 IO（CH 查询由 ClickhouseService 注入）
// 解析用字符串扫描 + std::regex(icase)，逐字对齐 NestJS 的 split/extract/normalize 语义

#pragma once

#include <json/json.h>

#include <map>
#include <string>
#include <vector>

namespace ChDdl {

struct ParsedColumn {
  std::string name;
  std::string type;
  std::string defaultKind;
  std::string defaultExpression;
};

struct ParsedTable {
  std::vector<ParsedColumn> columns;
  std::string engineFull;
  std::string partitionKey;
  std::string sortingKey;
  std::string ttl;
};

struct ParsedMaterializedView {
  std::string name;
  std::string toTable;
  std::string selectBody;
};

// 按 ; 切分 SQL 语句（跳过注释/引号/反引号内的分号），对齐 splitSqlStatements
std::vector<std::string> splitSqlStatements(const std::string& sql);
// 语句目标库名（CREATE TABLE / ALTER TABLE / CREATE MV 的 db. 前缀），无则空串
std::string extractTargetDatabase(const std::string& sql);

// 解析 DDL 中目标库的所有表定义（含 clone AS / ALTER ADD COLUMN 合并）
std::map<std::string, ParsedTable> parseDdlForDatabase(const std::string& content, const std::string& targetDb);
// 解析 DDL 中目标库的物化视图
std::vector<ParsedMaterializedView> parseDdlMaterializedViews(const std::string& content, const std::string& targetDb);

// normalize 助手（对齐 NestJS 同名函数）
std::string normalizeType(const std::string& type);
std::string normalizeDefault(const std::string& def);
std::string normalizeKey(const std::string& key);
std::string normalizeEngine(const std::string& engine);
std::string normalizeTtl(const std::string& ttl);
std::string extractEnginePart(const std::string& engineFull);
std::string extractTtlFromCreateQuery(const std::string& sql);
std::string extractMvToTable(const std::string& sql);
std::string extractMvSelect(const std::string& sql);
std::string normalizeMvSelect(const std::string& select);

}  // namespace ChDdl
