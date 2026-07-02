#include "modules/tool/GenService.h"

#include <drogon/drogon.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>

#include "common/Env.h"
#include "common/I18nCatalog.h"
#include "common/DbUtil.h"
#include "modules/tool/GenTemplates.h"
#include "modules/tool/GenUtils.h"
#include "common/ZipWriter.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace fs = std::filesystem;

namespace {
std::string js(const Json::Value& b, const char* k, const std::string& def = "") {
  return b.isMember(k) && !b[k].isNull() ? b[k].asString() : def;
}
std::string strVal(const Row& row, const char* col) { return row[col].isNull() ? "" : row[col].as<std::string>(); }
}  // namespace

GenService& GenService::instance() {
  static GenService inst;
  return inst;
}

std::string GenService::dbName() const { return Env::get().dbDatabase; }

// gen_table 行 → camelCase JSON
static Json::Value mapTableRow(const Row& row) {
  Json::Value o(Json::objectValue);
  o["tableId"] = row["table_id"].as<long>();
  o["tableName"] = strVal(row, "table_name");
  o["tableComment"] = strVal(row, "table_comment");
  o["className"] = strVal(row, "class_name");
  o["tplCategory"] = strVal(row, "tpl_category");
  o["packageName"] = strVal(row, "package_name");
  o["moduleName"] = strVal(row, "module_name");
  o["businessName"] = strVal(row, "business_name");
  o["functionName"] = strVal(row, "function_name");
  o["functionAuthor"] = strVal(row, "function_author");
  o["genType"] = strVal(row, "gen_type");
  o["genPath"] = strVal(row, "gen_path");
  o["parentMenuId"] = row["parent_menu_id"].isNull() ? Json::Value(Json::nullValue) : Json::Value(row["parent_menu_id"].as<long>());
  o["treeCode"] = strVal(row, "tree_code");
  o["treeParentCode"] = strVal(row, "tree_parent_code");
  o["treeName"] = strVal(row, "tree_name");
  o["subTableName"] = strVal(row, "sub_table_name");
  o["subTableFkName"] = strVal(row, "sub_table_fk_name");
  o["createTime"] = strVal(row, "create_time");
  o["updateTime"] = strVal(row, "update_time");
  o["createBy"] = strVal(row, "create_by");
  o["updateBy"] = strVal(row, "update_by");
  o["remark"] = strVal(row, "remark");
  return o;
}

// gen_table_column 行 → camelCase JSON
static Json::Value mapColumnRow(const Row& row) {
  Json::Value o(Json::objectValue);
  o["columnId"] = row["column_id"].as<long>();
  o["tableId"] = row["table_id"].as<long>();
  o["columnName"] = strVal(row, "column_name");
  o["columnComment"] = strVal(row, "column_comment");
  o["columnType"] = strVal(row, "column_type");
  o["javaType"] = strVal(row, "java_type");
  o["javaField"] = strVal(row, "java_field");
  o["isPk"] = strVal(row, "is_pk");
  o["isIncrement"] = strVal(row, "is_increment");
  o["isRequired"] = strVal(row, "is_required");
  o["isInsert"] = strVal(row, "is_insert");
  o["isEdit"] = strVal(row, "is_edit");
  o["isList"] = strVal(row, "is_list");
  o["isQuery"] = strVal(row, "is_query");
  o["queryType"] = strVal(row, "query_type");
  o["htmlType"] = strVal(row, "html_type");
  o["dictType"] = strVal(row, "dict_type");
  o["sort"] = row["sort"].as<int>();
  o["createTime"] = strVal(row, "create_time");
  o["updateTime"] = strVal(row, "update_time");
  o["createBy"] = strVal(row, "create_by");
  o["updateBy"] = strVal(row, "update_by");
  o["remark"] = strVal(row, "remark");
  return o;
}

Json::Value GenService::list(const std::string& tableName, const std::string& tableComment, long skip, long take) {
  std::string where = "1=1";
  if (!tableName.empty()) where += " AND table_name LIKE " + DbUtil::quote("%" + tableName + "%");
  if (!tableComment.empty()) where += " AND table_comment LIKE " + DbUtil::quote("%" + tableComment + "%");
  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM gen_table WHERE " + where);
  long total = cnt[0]["total"].as<long>();
  Json::Value rows(Json::arrayValue);
  if (take > 0) {
    std::string sql = "SELECT * FROM gen_table WHERE " + where + " ORDER BY table_id DESC LIMIT " +
                      std::to_string(skip) + ", " + std::to_string(take);
    Result r = db->execSqlSync(sql);
    for (const auto& row : r) rows.append(mapTableRow(row));
  }
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

Json::Value GenService::listDbTables(const std::string& tableName, const std::string& tableComment, long skip, long take) {
  auto db = DbUtil::db();
  std::string sql =
      "SELECT table_name AS tableName, table_comment AS tableComment, create_time AS createTime "
      "FROM information_schema.tables "
      "WHERE table_schema = " + DbUtil::quote(dbName()) +
      " AND table_name NOT IN ('gen_table', 'gen_table_column') "
      "AND table_name NOT IN (SELECT table_name FROM gen_table)";
  if (!tableName.empty()) sql += " AND table_name LIKE " + DbUtil::quote("%" + tableName + "%");
  if (!tableComment.empty()) sql += " AND table_comment LIKE " + DbUtil::quote("%" + tableComment + "%");
  sql += " ORDER BY create_time DESC";
  Result all = db->execSqlSync(sql);
  long total = static_cast<long>(all.size());
  // take 缺省回退 10（对齐 NestJS listDbTables 的 dto.take || 10）
  if (take <= 0) take = 10;
  if (skip < 0) skip = 0;
  Json::Value rows(Json::arrayValue);
  long idx = 0;
  for (const auto& row : all) {
    if (idx >= skip && idx < skip + take) {
      Json::Value o(Json::objectValue);
      o["tableName"] = strVal(row, "tableName");
      o["tableComment"] = strVal(row, "tableComment");
      o["createTime"] = strVal(row, "createTime");
      rows.append(o);
    }
    ++idx;
  }
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

Json::Value GenService::findColumns(long tableId) {
  Result r = DbUtil::db()->execSqlSync("SELECT * FROM gen_table_column WHERE table_id = ? ORDER BY sort ASC", tableId);
  Json::Value cols(Json::arrayValue);
  for (const auto& row : r) cols.append(mapColumnRow(row));
  return cols;
}

Json::Value GenService::getInfo(long tableId) {
  Result r = DbUtil::db()->execSqlSync("SELECT * FROM gen_table WHERE table_id = ?", tableId);
  if (r.empty()) throw ApiException("生成配置不存在", 500);
  Json::Value table = mapTableRow(r[0]);
  table["columns"] = findColumns(tableId);
  return table;
}

Json::Value GenService::readDbColumns(const std::string& tableName) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT column_name AS columnName, column_comment AS columnComment, column_type AS columnType, "
      "is_nullable AS isNullable, column_key AS columnKey, extra AS extra "
      "FROM information_schema.columns WHERE table_schema = ? AND table_name = ? ORDER BY ordinal_position",
      dbName(), tableName);
  Json::Value cols(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["columnName"] = strVal(row, "columnName");
    o["columnComment"] = strVal(row, "columnComment");
    o["columnType"] = strVal(row, "columnType");
    o["isNullable"] = strVal(row, "isNullable");
    o["columnKey"] = strVal(row, "columnKey");
    o["extra"] = strVal(row, "extra");
    cols.append(o);
  }
  return cols;
}

void GenService::importTables(const std::vector<std::string>& tableNames) {
  auto db = DbUtil::db();
  for (const auto& tableName : tableNames) {
    Result exist = db->execSqlSync("SELECT table_id FROM gen_table WHERE table_name = ?", tableName);
    if (!exist.empty()) continue;
    Result meta = db->execSqlSync(
        "SELECT table_comment AS tableComment FROM information_schema.tables WHERE table_schema = ? AND table_name = ?",
        dbName(), tableName);
    std::string tableComment = (!meta.empty() && !meta[0]["tableComment"].isNull()) ? meta[0]["tableComment"].as<std::string>() : "";
    std::string businessName = GenUtils::toCamelCase(GenUtils::stripTablePrefix(tableName));
    std::string className = GenUtils::toPascalCase(GenUtils::stripTablePrefix(tableName));
    std::string functionName = tableComment.empty() ? businessName : tableComment;
    std::string now = DbUtil::utcNow();
    db->execSqlSync(
        "INSERT INTO gen_table (table_name, table_comment, class_name, business_name, module_name, function_name, "
        "function_author, tpl_category, package_name, gen_type, gen_path, tree_code, tree_parent_code, tree_name, "
        "sub_table_name, sub_table_fk_name, create_time, update_time) "
        "VALUES (?, ?, ?, ?, 'system', ?, '', 'crud', '', '0', '/', '', '', '', '', '', ?, ?)",
        tableName, tableComment, className, businessName, functionName, now, now);
    Result idRow = db->execSqlSync("SELECT table_id FROM gen_table WHERE table_name = ?", tableName);
    if (idRow.empty()) continue;
    long tableId = idRow[0]["table_id"].as<long>();
    Json::Value dbCols = readDbColumns(tableName);
    int sort = 1;
    for (const auto& col : dbCols) {
      std::string columnType = js(col, "columnType");
      std::string columnName = js(col, "columnName");
      std::string javaType = GenUtils::mysqlToJavaType(columnType);
      std::string isPk = js(col, "columnKey") == "PRI" ? "1" : "0";
      bool isBase = GenUtils::isBaseColumn(columnName);
      std::string isIncrement = js(col, "extra").find("auto_increment") != std::string::npos ? "1" : "0";
      std::string isRequired = (js(col, "isNullable") == "NO" && isPk != "1" && !isBase) ? "1" : "0";
      std::string isInsert = isPk == "1" ? "0" : "1";
      std::string isEdit = (isPk == "1" || isBase) ? "0" : "1";
      std::string isList = isBase ? "0" : "1";
      std::string htmlType = GenUtils::inferHtmlType(columnName, javaType, GenUtils::isTextType(columnType));
      db->execSqlSync(
          "INSERT INTO gen_table_column (table_id, column_name, column_comment, column_type, java_type, java_field, "
          "is_pk, is_increment, is_required, is_insert, is_edit, is_list, is_query, query_type, html_type, dict_type, "
          "sort, create_time, update_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, '0', 'EQ', ?, '', ?, ?, ?)",
          tableId, columnName, js(col, "columnComment"), columnType, javaType, GenUtils::toCamelCase(columnName), isPk,
          isIncrement, isRequired, isInsert, isEdit, isList, htmlType, sort, now, now);
      ++sort;
    }
  }
}

void GenService::update(const Json::Value& dto) {
  long tableId = dto.isMember("tableId") && !dto["tableId"].isNull() ? dto["tableId"].asInt64() : 0;
  auto db = DbUtil::db();
  Result exist = db->execSqlSync("SELECT table_id FROM gen_table WHERE table_id = ?", tableId);
  if (exist.empty()) throw ApiException("生成配置不存在", 500);
  std::string now = DbUtil::utcNow();
  // 表行白名单：camelCase dto 键 → snake 列。缺省键不写（对齐 TypeORM 跳过 undefined）
  static const std::vector<std::pair<std::string, std::string>> tableMap = {
      {"tableComment", "table_comment"}, {"className", "class_name"}, {"functionName", "function_name"},
      {"functionAuthor", "function_author"}, {"remark", "remark"}, {"genType", "gen_type"},
      {"genPath", "gen_path"}, {"moduleName", "module_name"}, {"businessName", "business_name"},
      {"packageName", "package_name"}, {"parentMenuId", "parent_menu_id"}, {"tplCategory", "tpl_category"},
      {"treeCode", "tree_code"}, {"treeName", "tree_name"}, {"treeParentCode", "tree_parent_code"},
      {"subTableName", "sub_table_name"}, {"subTableFkName", "sub_table_fk_name"}};
  std::string setClause = "update_time = " + DbUtil::quote(now);
  for (const auto& [field, column] : tableMap) {
    if (!dto.isMember(field)) continue;
    if (column == "parent_menu_id") {
      if (dto[field].isNull()) {
        setClause += ", " + column + " = NULL";
      } else {
        setClause += ", " + column + " = " + std::to_string(dto[field].asInt64());
      }
    } else {
      setClause += ", " + column + " = " + DbUtil::quote(dto[field].asString());
    }
  }
  db->execSqlSync("UPDATE gen_table SET " + setClause + " WHERE table_id = " + std::to_string(tableId));

  // 列白名单：逐条 UPDATE（N=列数有界），columnId 为空跳过，缺省键不写
  static const std::vector<std::pair<std::string, std::string>> columnMap = {
      {"columnComment", "column_comment"}, {"javaType", "java_type"}, {"javaField", "java_field"},
      {"isInsert", "is_insert"}, {"isEdit", "is_edit"}, {"isList", "is_list"}, {"isQuery", "is_query"},
      {"isRequired", "is_required"}, {"queryType", "query_type"}, {"htmlType", "html_type"},
      {"dictType", "dict_type"}, {"sort", "sort"}};
  if (dto.isMember("columns") && dto["columns"].isArray()) {
    for (const auto& col : dto["columns"]) {
      long columnId = col.isMember("columnId") && !col["columnId"].isNull() ? col["columnId"].asInt64() : 0;
      if (columnId == 0) continue;
      std::string colSet = "update_time = " + DbUtil::quote(now);
      for (const auto& [field, column] : columnMap) {
        if (!col.isMember(field)) continue;
        if (column == "sort") {
          colSet += ", " + column + " = " + std::to_string(col[field].asInt64());
        } else {
          colSet += ", " + column + " = " + DbUtil::quote(col[field].asString());
        }
      }
      db->execSqlSync("UPDATE gen_table_column SET " + colSet + " WHERE column_id = " + std::to_string(columnId));
    }
  }
}

void GenService::remove(const std::vector<long>& tableIds) {
  if (tableIds.empty()) return;
  std::string ids = DbUtil::joinIds(tableIds);
  auto db = DbUtil::db();
  db->execSqlSync("DELETE FROM gen_table WHERE table_id IN (" + ids + ")");
  db->execSqlSync("DELETE FROM gen_table_column WHERE table_id IN (" + ids + ")");
}

Json::Value GenService::preview(long tableId) {
  Json::Value table = getInfo(tableId);
  return GenTemplates::renderAll(table, table["columns"]);
}

// 生成输出目录限定在沙箱根(codegen-output)内：禁止用绝对路径 / .. 逃逸沙箱
// （防"代码生成权限"放大成服务端任意路径写文件，对齐 NestJS resolveOutDir）
static std::string resolveOutDir(const Json::Value& table) {
  fs::path sandboxRoot = fs::absolute(fs::path(std::getenv("CODEGEN_OUTPUT_DIR") ? std::getenv("CODEGEN_OUTPUT_DIR") : "codegen-output"));
  std::string genType = js(table, "genType");
  std::string genPath = js(table, "genPath");
  std::string businessName = js(table, "businessName");
  std::string sub;
  if (genType == "1" && !genPath.empty() && genPath != "/") {
    // 去掉前导斜杠，作为沙箱内子路径
    size_t start = genPath.find_first_not_of("/\\");
    sub = start == std::string::npos ? "" : genPath.substr(start);
  } else {
    sub = businessName.empty() ? "gen" : businessName;
  }
  fs::path outDir = fs::weakly_canonical(sandboxRoot / sub);
  // 越界校验：outDir 必须等于或位于 sandboxRoot 之下
  std::string root = sandboxRoot.lexically_normal().string();
  std::string out = outDir.lexically_normal().string();
  if (out != root && out.compare(0, root.size() + 1, root + static_cast<char>(fs::path::preferred_separator)) != 0) {
    throw ApiException("生成路径越界，必须位于 codegen-output 沙箱目录内", 500);
  }
  return out;
}

Json::Value GenService::genCode(const std::string& tableName) {
  Result r = DbUtil::db()->execSqlSync("SELECT * FROM gen_table WHERE table_name = ?", tableName);
  if (r.empty()) throw ApiException("未导入该表，请先导入", 500);
  Json::Value table = mapTableRow(r[0]);
  table["columns"] = findColumns(table["tableId"].asInt64());
  Json::Value files = GenTemplates::renderAll(table, table["columns"]);
  std::string outDir = resolveOutDir(table);
  for (const auto& rel : files.getMemberNames()) {
    fs::path full = fs::path(outDir) / rel;
    fs::create_directories(full.parent_path());
    std::ofstream ofs(full, std::ios::binary | std::ios::trunc);
    ofs << files[rel].asString();
  }
  Json::Value data(Json::objectValue);
  data["path"] = outDir;
  return data;
}

std::string GenService::batchGenCode(const std::vector<std::string>& tableNames) {
  if (tableNames.empty()) throw ApiException("未选择要生成的表", 500);
  auto db = DbUtil::db();
  std::vector<ZipWriter::Entry> entries;
  bool any = false;
  for (const auto& tableName : tableNames) {
    Result r = db->execSqlSync("SELECT * FROM gen_table WHERE table_name = ?", tableName);
    if (r.empty()) continue;
    any = true;
    Json::Value table = mapTableRow(r[0]);
    table["columns"] = findColumns(table["tableId"].asInt64());
    Json::Value files = GenTemplates::renderAll(table, table["columns"]);
    for (const auto& rel : files.getMemberNames()) entries.push_back({rel, files[rel].asString()});
  }
  if (!any) throw ApiException("未导入所选表，请先导入", 500);
  return ZipWriter::build(entries);
}

void GenService::synchDb(const std::string& tableName) {
  auto db = DbUtil::db();
  Result tr = db->execSqlSync("SELECT table_id FROM gen_table WHERE table_name = ?", tableName);
  if (tr.empty()) throw ApiException("未导入该表", 500);
  long tableId = tr[0]["table_id"].as<long>();
  Json::Value dbCols = readDbColumns(tableName);
  Json::Value existing = findColumns(tableId);
  std::set<std::string> existingNames, dbNames;
  for (const auto& c : existing) existingNames.insert(js(c, "columnName"));
  for (const auto& c : dbCols) dbNames.insert(js(c, "columnName"));
  std::string now = DbUtil::utcNow();
  // 新增：DB 有但配置无
  int sort = static_cast<int>(existing.size()) + 1;
  for (const auto& col : dbCols) {
    std::string columnName = js(col, "columnName");
    if (existingNames.count(columnName)) continue;
    std::string columnType = js(col, "columnType");
    std::string javaType = GenUtils::mysqlToJavaType(columnType);
    std::string isPk = js(col, "columnKey") == "PRI" ? "1" : "0";
    bool isBase = GenUtils::isBaseColumn(columnName);
    std::string isIncrement = js(col, "extra").find("auto_increment") != std::string::npos ? "1" : "0";
    std::string isRequired = (js(col, "isNullable") == "NO" && isPk != "1" && !isBase) ? "1" : "0";
    std::string isInsert = isPk == "1" ? "0" : "1";
    std::string isEdit = (isPk == "1" || isBase) ? "0" : "1";
    std::string isList = isBase ? "0" : "1";
    std::string htmlType = GenUtils::inferHtmlType(columnName, javaType, GenUtils::isTextType(columnType));
    db->execSqlSync(
        "INSERT INTO gen_table_column (table_id, column_name, column_comment, column_type, java_type, java_field, "
        "is_pk, is_increment, is_required, is_insert, is_edit, is_list, is_query, query_type, html_type, dict_type, "
        "sort, create_time, update_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, '0', 'EQ', ?, '', ?, ?, ?)",
        tableId, columnName, js(col, "columnComment"), columnType, javaType, GenUtils::toCamelCase(columnName), isPk,
        isIncrement, isRequired, isInsert, isEdit, isList, htmlType, sort, now, now);
    ++sort;
  }
  // 删除：配置有但 DB 无
  std::vector<long> removeIds;
  for (const auto& col : existing) {
    if (!dbNames.count(js(col, "columnName"))) removeIds.push_back(col["columnId"].asInt64());
  }
  if (!removeIds.empty()) {
    db->execSqlSync("DELETE FROM gen_table_column WHERE column_id IN (" + DbUtil::joinIds(removeIds) + ")");
  }
}
