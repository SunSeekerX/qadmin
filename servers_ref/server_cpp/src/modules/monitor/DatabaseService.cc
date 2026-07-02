#include "modules/monitor/DatabaseService.h"

#include <drogon/drogon.h>

#include <regex>
#include <vector>

#include "common/I18nCatalog.h"
#include "common/DbUtil.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace {
// 表名/列名合法字符：仅字母数字下划线（防注入第一道；再过 information_schema 存在性）
bool validName(const std::string& name) {
  static const std::regex pattern("^[a-zA-Z0-9_]+$");
  return std::regex_match(name, pattern);
}

std::string validateTableName(const std::string& tableName, const std::string& lang) {
  if (!validName(tableName)) throw ApiException("非法表名", 500);
  Result r = DbUtil::db()->execSqlSync(
      "SELECT TABLE_NAME AS name FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ?",
      tableName);
  if (r.empty()) throw ApiException("表不存在", 500);
  return r[0]["name"].as<std::string>();
}

std::string validateColumnName(const std::string& tableName, const std::string& columnName, const std::string& lang) {
  if (!validName(columnName)) throw ApiException("非法列名", 500);
  Result r = DbUtil::db()->execSqlSync(
      "SELECT COLUMN_NAME AS name FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? "
      "AND COLUMN_NAME = ?",
      tableName, columnName);
  if (r.empty()) throw ApiException("列不存在", 500);
  return r[0]["name"].as<std::string>();
}

std::vector<std::string> primaryKeyColumns(const std::string& tableName) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT COLUMN_NAME AS name FROM information_schema.KEY_COLUMN_USAGE WHERE TABLE_SCHEMA = DATABASE() AND "
      "TABLE_NAME = ? AND CONSTRAINT_NAME = 'PRIMARY' ORDER BY ORDINAL_POSITION",
      tableName);
  std::vector<std::string> cols;
  for (const auto& row : r) cols.push_back(row["name"].as<std::string>());
  return cols;
}

std::string sv(const Row& row, const char* col) { return row[col].isNull() ? "" : row[col].as<std::string>(); }
}  // namespace

Json::Value DatabaseService::listTables() {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT TABLE_NAME AS tableName, AUTO_INCREMENT AS autoIncrement, UPDATE_TIME AS updateTime, "
      "DATA_LENGTH AS dataLength, INDEX_LENGTH AS indexLength, ENGINE AS engine, TABLE_ROWS AS tableRows, "
      "TABLE_COMMENT AS tableComment, CREATE_TIME AS createTime "
      "FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() ORDER BY TABLE_NAME");
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["tableName"] = sv(row, "tableName");
    o["autoIncrement"] = row["autoIncrement"].isNull() ? Json::Value(Json::nullValue)
                                                       : Json::Value(std::to_string(row["autoIncrement"].as<long>()));
    o["updateTime"] = row["updateTime"].isNull() ? Json::Value(Json::nullValue) : Json::Value(sv(row, "updateTime"));
    o["dataLength"] = std::to_string(row["dataLength"].isNull() ? 0 : row["dataLength"].as<long long>());
    o["indexLength"] = std::to_string(row["indexLength"].isNull() ? 0 : row["indexLength"].as<long long>());
    o["engine"] = sv(row, "engine");
    o["tableRows"] = static_cast<Json::Int64>(row["tableRows"].isNull() ? 0 : row["tableRows"].as<long long>());
    o["tableComment"] = sv(row, "tableComment");
    o["createTime"] = sv(row, "createTime");
    rows.append(o);
  }
  return rows;
}

Json::Value DatabaseService::getColumns(const std::string& tableName, const std::string& lang) {
  std::string safe = validateTableName(tableName, lang);
  Result r = DbUtil::db()->execSqlSync(
      "SELECT COLUMN_NAME AS columnName, COLUMN_TYPE AS columnType, IS_NULLABLE AS isNullable, "
      "COLUMN_DEFAULT AS columnDefault, COLUMN_COMMENT AS columnComment, COLUMN_KEY AS columnKey, EXTRA AS extra, "
      "ORDINAL_POSITION AS ordinalPosition FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND "
      "TABLE_NAME = ? ORDER BY ORDINAL_POSITION",
      safe);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["columnName"] = sv(row, "columnName");
    o["columnType"] = sv(row, "columnType");
    o["isNullable"] = sv(row, "isNullable");
    o["columnDefault"] =
        row["columnDefault"].isNull() ? Json::Value(Json::nullValue) : Json::Value(sv(row, "columnDefault"));
    o["columnComment"] = sv(row, "columnComment");
    o["columnKey"] = sv(row, "columnKey");
    o["extra"] = sv(row, "extra");
    o["ordinalPosition"] = row["ordinalPosition"].as<int>();
    rows.append(o);
  }
  return rows;
}

Json::Value DatabaseService::getIndexes(const std::string& tableName, const std::string& lang) {
  std::string safe = validateTableName(tableName, lang);
  Result r = DbUtil::db()->execSqlSync("SHOW INDEX FROM `" + safe + "`");
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    for (const auto& field : row) o[field.name()] = field.isNull() ? Json::Value(Json::nullValue)
                                                                    : Json::Value(field.as<std::string>());
    rows.append(o);
  }
  return rows;
}

Json::Value DatabaseService::getTableData(const std::string& tableName, const std::string& filterColumn,
                                          const std::string& filterValue, const std::string& filterMode,
                                          const std::string& orderByColumn, const std::string& isAsc, long pageNum,
                                          long pageSize, const std::string& lang) {
  std::string safe = validateTableName(tableName, lang);
  if (pageNum < 1) pageNum = 1;
  if (pageSize < 1 || pageSize > 1000) pageSize = 100;

  // WHERE：仅当列名与值都非空才过滤（值经 quote 转义内联）
  std::string whereClause;
  if (!filterColumn.empty() && !filterValue.empty()) {
    std::string safeCol = validateColumnName(safe, filterColumn, lang);
    if (filterMode == "exact")
      whereClause = "WHERE `" + safeCol + "` = " + DbUtil::quote(filterValue);
    else
      whereClause = "WHERE `" + safeCol + "` LIKE " + DbUtil::quote("%" + filterValue + "%");
  }

  // ORDER BY：指定列 + 追加主键列稳定；否则纯主键升序；都无则不排序
  auto pkCols = primaryKeyColumns(safe);
  std::string orderClause;
  if (!orderByColumn.empty()) {
    std::string safeOrderCol = validateColumnName(safe, orderByColumn, lang);
    std::string dir = isAsc == "ascending" ? "ASC" : "DESC";
    orderClause = "ORDER BY `" + safeOrderCol + "` " + dir;
    for (const auto& pk : pkCols)
      if (pk != safeOrderCol) orderClause += ", `" + pk + "` " + dir;
  } else if (!pkCols.empty()) {
    orderClause = "ORDER BY ";
    for (size_t i = 0; i < pkCols.size(); ++i) orderClause += (i ? ", " : "") + ("`" + pkCols[i] + "` ASC");
  }

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM `" + safe + "` " + whereClause);
  long total = cnt[0]["total"].as<long>();

  long offset = (pageNum - 1) * pageSize;
  Result r = db->execSqlSync("SELECT * FROM `" + safe + "` " + whereClause + " " + orderClause + " LIMIT " +
                             std::to_string(pageSize) + " OFFSET " + std::to_string(offset));

  Json::Value rows(Json::arrayValue);
  Json::Value columns(Json::arrayValue);
  bool firstRow = true;
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    for (const auto& field : row) {
      if (firstRow) columns.append(field.name());
      // 通用行浏览统一以字符串呈现（值经驱动转义，前端表格直接展示）
      o[field.name()] = field.isNull() ? Json::Value(Json::nullValue) : Json::Value(field.as<std::string>());
    }
    firstRow = false;
    rows.append(o);
  }
  // 空表时列名从 information_schema 取
  if (columns.empty()) {
    Result colR = db->execSqlSync(
        "SELECT COLUMN_NAME AS name FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? "
        "ORDER BY ORDINAL_POSITION",
        safe);
    for (const auto& row : colR) columns.append(row["name"].as<std::string>());
  }

  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  data["columns"] = columns;
  return data;
}

Json::Value DatabaseService::getCreateSql(const std::string& tableName, const std::string& lang) {
  std::string safe = validateTableName(tableName, lang);
  Result r = DbUtil::db()->execSqlSync("SHOW CREATE TABLE `" + safe + "`");
  Json::Value o(Json::objectValue);
  o["tableName"] = safe;
  // SHOW CREATE TABLE 返回列名 "Create Table"（含空格）
  o["createSql"] = r.empty() ? "" : (r[0]["Create Table"].isNull() ? "" : r[0]["Create Table"].as<std::string>());
  return o;
}
