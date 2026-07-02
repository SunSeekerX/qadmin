#include "modules/monitor/ClickhouseService.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <map>
#include <regex>
#include <set>
#include <sstream>

#include "common/Env.h"
#include "common/I18nCatalog.h"
#include "modules/monitor/ClickhouseDdl.h"
#include "shared/ClickHouseClient.h"

namespace {
constexpr long kLimit = 500;

std::string cs(const Json::Value& row, const char* key) {
  return row.isMember(key) && !row[key].isNull() ? row[key].asString() : "";
}
long long ci(const Json::Value& row, const char* key) {
  if (!row.isMember(key) || row[key].isNull()) return 0;
  if (row[key].isString()) {
    try {
      return std::stoll(row[key].asString());
    } catch (...) {
      return 0;
    }
  }
  return row[key].asInt64();
}

std::string validateTableName(const std::string& tableName, const std::string& lang) {
  auto rows = ClickHouseClient::query(
      "SELECT name FROM system.tables WHERE database = currentDatabase() AND name = {name:String}",
      {{"name", tableName}});
  if (rows.empty()) throw ApiException("表不存在", 500);
  return rows[0]["name"].asString();
}

std::string validateColumnName(const std::string& tableName, const std::string& columnName, const std::string& lang) {
  auto rows = ClickHouseClient::query(
      "SELECT name FROM system.columns WHERE database = currentDatabase() AND table = {t:String} AND name = {n:String}",
      {{"t", tableName}, {"n", columnName}});
  if (rows.empty()) throw ApiException("列不存在", 500);
  return rows[0]["name"].asString();
}

// DDL 文件读取（__DB__ 占位按当前库名替换）
std::string readDdlFile(const std::string& lang) {
  std::string path = Env::get().clickhouseDdlDir;
  if (!path.empty() && path.back() == '/') path.pop_back();
  path += "/clickhouse_ddl.sql";
  std::ifstream f(path);
  if (!f) throw ApiException("clickhouse_ddl.sql 文件不存在", 500);
  std::stringstream ss;
  ss << f.rdbuf();
  std::string raw = ss.str();
  std::string db = ClickHouseClient::database();
  std::string out;
  std::string token = "__DB__";
  size_t pos = 0, found;
  while ((found = raw.find(token, pos)) != std::string::npos) {
    out += raw.substr(pos, found - pos) + db;
    pos = found + token.size();
  }
  out += raw.substr(pos);
  return out;
}
}  // namespace

Json::Value ClickhouseService::getTables() {
  auto tables = ClickHouseClient::query(
      "SELECT name AS tableName, engine, total_rows AS totalRows, total_bytes AS totalBytes, "
      "partition_key AS partitionKey, sorting_key AS sortingKey, primary_key AS primaryKey, "
      "metadata_modification_time AS metadataModificationTime FROM system.tables "
      "WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View') ORDER BY name");
  auto parts = ClickHouseClient::query(
      "SELECT table AS tableName, count() AS partitionCount, sum(rows) AS activeRows, sum(bytes_on_disk) AS diskBytes, "
      "min(min_date) AS minDate, max(max_date) AS maxDate FROM system.parts "
      "WHERE database = currentDatabase() AND active = 1 GROUP BY table ORDER BY table");

  Json::Value rows(Json::arrayValue);
  for (const auto& t : tables) {
    std::string name = cs(t, "tableName");
    const Json::Value* p = nullptr;
    for (const auto& pp : parts)
      if (cs(pp, "tableName") == name) {
        p = &pp;
        break;
      }
    Json::Value o(Json::objectValue);
    o["tableName"] = name;
    o["engine"] = cs(t, "engine");
    o["totalRows"] = static_cast<Json::Int64>(ci(t, "totalRows"));
    o["totalBytes"] = static_cast<Json::Int64>(ci(t, "totalBytes"));
    o["partitionKey"] = cs(t, "partitionKey");
    o["sortingKey"] = cs(t, "sortingKey");
    o["primaryKey"] = cs(t, "primaryKey");
    o["metadataModificationTime"] = cs(t, "metadataModificationTime");
    o["partitionCount"] = static_cast<Json::Int64>(p ? ci(*p, "partitionCount") : 0);
    o["activeRows"] = static_cast<Json::Int64>(p ? ci(*p, "activeRows") : 0);
    o["diskBytes"] = static_cast<Json::Int64>(p ? ci(*p, "diskBytes") : 0);
    o["minDate"] = p ? cs(*p, "minDate") : "";
    o["maxDate"] = p ? cs(*p, "maxDate") : "";
    rows.append(o);
  }
  return rows;
}

Json::Value ClickhouseService::getColumns(const std::string& tableName, const std::string& lang) {
  std::string safe = validateTableName(tableName, lang);
  auto cols = ClickHouseClient::query(
      "SELECT name AS columnName, type AS columnType, default_kind AS defaultKind, "
      "default_expression AS defaultExpression, comment, is_in_sorting_key AS isInSortingKey, "
      "is_in_primary_key AS isInPrimaryKey, is_in_partition_key AS isInPartitionKey FROM system.columns "
      "WHERE database = currentDatabase() AND table = {t:String} ORDER BY position",
      {{"t", safe}});
  Json::Value rows(Json::arrayValue);
  for (const auto& c : cols) rows.append(c);
  return rows;
}

Json::Value ClickhouseService::getTableData(const std::string& tableName, const std::string& filterColumn,
                                            const std::string& filterValue, const std::string& filterMode,
                                            const std::string& orderByColumn, const std::string& isAsc, long pageNum,
                                            long pageSize, const std::string& lang) {
  std::string safe = validateTableName(tableName, lang);
  auto tableInfo = ClickHouseClient::query(
      "SELECT sorting_key AS sortingKey FROM system.tables WHERE database = currentDatabase() AND name = {t:String}",
      {{"t", safe}});
  std::string sortingKey = tableInfo.empty() ? "" : cs(tableInfo[0], "sortingKey");

  std::map<std::string, std::string> params;
  std::string whereClause;
  if (!filterColumn.empty() && !filterValue.empty()) {
    std::string safeCol = validateColumnName(safe, filterColumn, lang);
    if (filterMode == "exact") {
      whereClause = "WHERE `" + safeCol + "` = {filterVal:String}";
      params["filterVal"] = filterValue;
    } else {
      whereClause = "WHERE toString(`" + safeCol + "`) LIKE {filterVal:String}";
      params["filterVal"] = "%" + filterValue + "%";
    }
  }

  std::string orderClause;
  if (!orderByColumn.empty()) {
    std::string safeOrderCol = validateColumnName(safe, orderByColumn, lang);
    orderClause = "ORDER BY `" + safeOrderCol + "` " + (isAsc == "ascending" ? "ASC" : "DESC");
  } else if (!sortingKey.empty()) {
    orderClause = "ORDER BY " + sortingKey;
  }

  if (pageNum < 1) pageNum = 1;
  if (pageSize < 1) pageSize = kLimit;
  long offset = (pageNum - 1) * pageSize;
  params["lim"] = std::to_string(pageSize);
  params["off"] = std::to_string(offset);

  auto countRows = ClickHouseClient::query("SELECT count() AS total FROM `" + safe + "` " + whereClause, params);
  long long total = countRows.empty() ? 0 : ci(countRows[0], "total");

  auto rows = ClickHouseClient::query(
      "SELECT * FROM `" + safe + "` " + whereClause + " " + orderClause + " LIMIT {lim:UInt32} OFFSET {off:UInt32}",
      params);

  Json::Value rowArr(Json::arrayValue);
  Json::Value columns(Json::arrayValue);
  for (const auto& r : rows) rowArr.append(r);
  if (!rows.empty()) {
    for (const auto& name : rows[0].getMemberNames()) columns.append(name);
  } else {
    auto colResult = ClickHouseClient::query(
        "SELECT name AS columnName FROM system.columns WHERE database = currentDatabase() AND table = {t:String} "
        "ORDER BY position",
        {{"t", safe}});
    for (const auto& c : colResult) columns.append(cs(c, "columnName"));
  }

  Json::Value data(Json::objectValue);
  data["rows"] = rowArr;
  data["total"] = static_cast<Json::Int64>(total);
  data["columns"] = columns;
  return data;
}

Json::Value ClickhouseService::getCreateSql(const std::string& tableName, const std::string& lang) {
  std::string safe = validateTableName(tableName, lang);
  auto rows = ClickHouseClient::query("SHOW CREATE TABLE `" + safe + "`");
  Json::Value o(Json::objectValue);
  o["tableName"] = safe;
  o["createSql"] = rows.empty() ? "" : cs(rows[0], "statement");
  return o;
}

Json::Value ClickhouseService::getOverview() {
  Json::Value empty(Json::objectValue);
  empty["connected"] = false;
  empty["version"] = "";
  empty["database"] = "";
  empty["uptime"] = "";
  empty["tableCount"] = 0;
  empty["totalRows"] = 0;
  empty["totalBytes"] = 0;
  empty["topTables"] = Json::Value(Json::arrayValue);
  try {
    auto meta = ClickHouseClient::query("SELECT version() AS version, toString(uptime()) AS uptime, currentDatabase() AS db");
    auto parts = ClickHouseClient::query(
        "SELECT table AS tableName, sum(rows) AS rows, sum(bytes_on_disk) AS bytes FROM system.parts "
        "WHERE database = currentDatabase() AND active = 1 GROUP BY table ORDER BY bytes DESC");
    long long totalRows = 0, totalBytes = 0;
    for (const auto& p : parts) {
      totalRows += ci(p, "rows");
      totalBytes += ci(p, "bytes");
    }
    long long uptimeSeconds = meta.empty() ? 0 : ci(meta[0], "uptime");
    long long days = uptimeSeconds / 86400, hours = (uptimeSeconds % 86400) / 3600, minutes = (uptimeSeconds % 3600) / 60;
    Json::Value o(Json::objectValue);
    o["connected"] = true;
    o["version"] = meta.empty() ? "" : cs(meta[0], "version");
    o["database"] = meta.empty() ? "" : cs(meta[0], "db");
    o["uptime"] = std::to_string(days) + "天" + std::to_string(hours) + "小时" + std::to_string(minutes) + "分钟";
    o["tableCount"] = static_cast<Json::Int64>(parts.size());
    o["totalRows"] = static_cast<Json::Int64>(totalRows);
    o["totalBytes"] = static_cast<Json::Int64>(totalBytes);
    Json::Value top(Json::arrayValue);
    for (size_t i = 0; i < parts.size() && i < 5; ++i) {
      Json::Value t(Json::objectValue);
      t["tableName"] = cs(parts[i], "tableName");
      t["rows"] = static_cast<Json::Int64>(ci(parts[i], "rows"));
      t["bytes"] = static_cast<Json::Int64>(ci(parts[i], "bytes"));
      top.append(t);
    }
    o["topTables"] = top;
    return o;
  } catch (const std::exception& e) {
    std::cerr << "[clickhouse] getOverview 降级: " << e.what() << '\n';
    return empty;
  }
}

Json::Value ClickhouseService::getDdlContent(const std::string& lang) {
  Json::Value o(Json::objectValue);
  o["content"] = readDdlFile(lang);
  o["database"] = ClickHouseClient::database();
  return o;
}

Json::Value ClickhouseService::getSchemaSnapshot() {
  auto tables = ClickHouseClient::query(
      "SELECT name AS tableName, engine, engine_full AS engineFull, partition_key AS partitionKey, "
      "sorting_key AS sortingKey, primary_key AS primaryKey, sampling_key AS samplingKey, "
      "create_table_query AS createTableQuery FROM system.tables "
      "WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View') ORDER BY name");
  auto allColumns = ClickHouseClient::query(
      "SELECT table AS tableName, name, type, default_kind AS defaultKind, default_expression AS defaultExpression "
      "FROM system.columns WHERE database = currentDatabase() ORDER BY table, position");

  Json::Value root(Json::objectValue);
  root["database"] = ClickHouseClient::database();
  Json::Value tableArr(Json::arrayValue);
  for (const auto& t : tables) {
    std::string name = cs(t, "tableName");
    Json::Value cols(Json::arrayValue);
    for (const auto& c : allColumns)
      if (cs(c, "tableName") == name) {
        Json::Value col(Json::objectValue);
        col["name"] = cs(c, "name");
        col["type"] = cs(c, "type");
        col["defaultKind"] = cs(c, "defaultKind");
        col["defaultExpression"] = cs(c, "defaultExpression");
        cols.append(col);
      }
    Json::Value o(Json::objectValue);
    o["tableName"] = name;
    o["engine"] = cs(t, "engine");
    o["engineFull"] = cs(t, "engineFull");
    o["partitionKey"] = cs(t, "partitionKey");
    o["sortingKey"] = cs(t, "sortingKey");
    o["primaryKey"] = cs(t, "primaryKey");
    o["samplingKey"] = cs(t, "samplingKey");
    o["ttlExpression"] = ChDdl::extractTtlFromCreateQuery(cs(t, "createTableQuery"));  // 从 create_table_query 正则提取 TTL
    o["columns"] = cols;
    o["createTableSql"] = cs(t, "createTableQuery");
    tableArr.append(o);
  }
  root["tables"] = tableArr;
  return root;
}

// schema 漂移比对（对齐 NestJS getSchemaDiff）：DDL 期望表/MV vs 库实际 schema
Json::Value ClickhouseService::getSchemaDiff(const std::string& lang) {
  std::string content = readDdlFile(lang);
  std::string currentDb = ClickHouseClient::database();

  auto expectedTables = ChDdl::parseDdlForDatabase(content, currentDb);
  auto expectedMvs = ChDdl::parseDdlMaterializedViews(content, currentDb);

  auto actualTables = ClickHouseClient::query(
      "SELECT name, engine, engine_full AS engineFull, partition_key AS partitionKey, "
      "sorting_key AS sortingKey, create_table_query AS createTableQuery FROM system.tables "
      "WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View')");
  auto actualColumns = ClickHouseClient::query(
      "SELECT table, name, type, default_kind AS defaultKind, default_expression AS defaultExpression "
      "FROM system.columns WHERE database = currentDatabase() ORDER BY table, position");
  auto actualMvs = ClickHouseClient::query(
      "SELECT name, create_table_query AS createTableQuery FROM system.tables "
      "WHERE database = currentDatabase() AND engine = 'MaterializedView'");

  // 实际表/列索引
  std::map<std::string, const Json::Value*> actualTableMap;
  for (const auto& t : actualTables) actualTableMap[cs(t, "name")] = &t;
  std::map<std::string, std::vector<const Json::Value*>> actualColMap;
  for (const auto& c : actualColumns) actualColMap[cs(c, "table")].push_back(&c);

  Json::Value diffs(Json::arrayValue);
  for (const auto& [tableName, expected] : expectedTables) {
    auto atIt = actualTableMap.find(tableName);
    if (atIt == actualTableMap.end()) {
      Json::Value d(Json::objectValue);
      d["tableName"] = tableName;
      d["status"] = "missing";
      Json::Value mc(Json::arrayValue);
      for (const auto& c : expected.columns) {
        Json::Value col(Json::objectValue);
        col["name"] = c.name;
        col["type"] = c.type;
        col["defaultKind"] = c.defaultKind;
        col["defaultExpression"] = c.defaultExpression;
        mc.append(col);
      }
      d["missingColumns"] = mc;
      d["typeChanges"] = Json::Value(Json::arrayValue);
      d["defaultChanges"] = Json::Value(Json::arrayValue);
      d["extraColumns"] = Json::Value(Json::arrayValue);
      d["engineDiff"] = Json::Value(Json::nullValue);
      d["sortingKeyDiff"] = Json::Value(Json::nullValue);
      d["partitionKeyDiff"] = Json::Value(Json::nullValue);
      d["ttlDiff"] = Json::Value(Json::nullValue);
      diffs.append(d);
      continue;
    }
    const Json::Value& actualTable = *atIt->second;
    const auto& actualCols = actualColMap[tableName];
    std::map<std::string, const Json::Value*> actualColByName;
    for (const auto* c : actualCols) actualColByName[cs(*c, "name")] = c;

    Json::Value missingColumns(Json::arrayValue), typeChanges(Json::arrayValue), defaultChanges(Json::arrayValue);
    for (const auto& expCol : expected.columns) {
      auto acIt = actualColByName.find(expCol.name);
      if (acIt == actualColByName.end()) {
        Json::Value col(Json::objectValue);
        col["name"] = expCol.name;
        col["type"] = expCol.type;
        col["defaultKind"] = expCol.defaultKind;
        col["defaultExpression"] = expCol.defaultExpression;
        missingColumns.append(col);
      } else {
        const Json::Value& actual = *acIt->second;
        if (ChDdl::normalizeType(expCol.type) != ChDdl::normalizeType(cs(actual, "type"))) {
          Json::Value tc(Json::objectValue);
          tc["name"] = expCol.name;
          tc["expected"] = expCol.type;
          tc["actual"] = cs(actual, "type");
          typeChanges.append(tc);
        }
        auto joinDef = [](const std::string& k, const std::string& e) {
          if (k.empty()) return e;
          if (e.empty()) return k;
          return k + " " + e;
        };
        std::string expDef = joinDef(expCol.defaultKind, expCol.defaultExpression);
        std::string actDef = joinDef(cs(actual, "defaultKind"), cs(actual, "defaultExpression"));
        if (ChDdl::normalizeDefault(expDef) != ChDdl::normalizeDefault(actDef)) {
          Json::Value dc(Json::objectValue);
          dc["name"] = expCol.name;
          dc["expected"] = expDef.empty() ? "(none)" : expDef;
          dc["actual"] = actDef.empty() ? "(none)" : actDef;
          defaultChanges.append(dc);
        }
      }
    }

    std::set<std::string> expectedColNames;
    for (const auto& c : expected.columns) expectedColNames.insert(c.name);
    Json::Value extraColumns(Json::arrayValue);
    for (const auto* c : actualCols)
      if (!expectedColNames.count(cs(*c, "name"))) extraColumns.append(cs(*c, "name"));

    std::string actualEnginePart = ChDdl::extractEnginePart(cs(actualTable, "engineFull"));
    Json::Value engineDiff(Json::nullValue);
    if (ChDdl::normalizeEngine(expected.engineFull) != ChDdl::normalizeEngine(actualEnginePart)) {
      engineDiff = Json::Value(Json::objectValue);
      engineDiff["expected"] = expected.engineFull;
      engineDiff["actual"] = actualEnginePart;
    }
    Json::Value sortingKeyDiff(Json::nullValue);
    if (!expected.sortingKey.empty() &&
        ChDdl::normalizeKey(expected.sortingKey) != ChDdl::normalizeKey(cs(actualTable, "sortingKey"))) {
      sortingKeyDiff = Json::Value(Json::objectValue);
      sortingKeyDiff["expected"] = expected.sortingKey;
      sortingKeyDiff["actual"] = cs(actualTable, "sortingKey");
    }
    Json::Value partitionKeyDiff(Json::nullValue);
    if (!expected.partitionKey.empty() &&
        ChDdl::normalizeKey(expected.partitionKey) != ChDdl::normalizeKey(cs(actualTable, "partitionKey"))) {
      partitionKeyDiff = Json::Value(Json::objectValue);
      partitionKeyDiff["expected"] = expected.partitionKey;
      partitionKeyDiff["actual"] = cs(actualTable, "partitionKey");
    }
    std::string actualTtl = ChDdl::extractTtlFromCreateQuery(cs(actualTable, "createTableQuery"));
    Json::Value ttlDiff(Json::nullValue);
    if ((!expected.ttl.empty() || !actualTtl.empty()) &&
        ChDdl::normalizeTtl(expected.ttl) != ChDdl::normalizeTtl(actualTtl)) {
      ttlDiff = Json::Value(Json::objectValue);
      ttlDiff["expected"] = expected.ttl.empty() ? "(none)" : expected.ttl;
      ttlDiff["actual"] = actualTtl.empty() ? "(none)" : actualTtl;
    }

    bool hasDrift = missingColumns.size() || typeChanges.size() || defaultChanges.size() || extraColumns.size() ||
                    !engineDiff.isNull() || !sortingKeyDiff.isNull() || !partitionKeyDiff.isNull() ||
                    !ttlDiff.isNull();
    Json::Value d(Json::objectValue);
    d["tableName"] = tableName;
    d["status"] = hasDrift ? "drift" : "ok";
    d["missingColumns"] = missingColumns;
    d["typeChanges"] = typeChanges;
    d["defaultChanges"] = defaultChanges;
    d["extraColumns"] = extraColumns;
    d["engineDiff"] = engineDiff;
    d["sortingKeyDiff"] = sortingKeyDiff;
    d["partitionKeyDiff"] = partitionKeyDiff;
    d["ttlDiff"] = ttlDiff;
    diffs.append(d);
  }

  Json::Value unexpectedTables(Json::arrayValue);
  for (const auto& t : actualTables)
    if (!expectedTables.count(cs(t, "name"))) unexpectedTables.append(cs(t, "name"));

  // 物化视图 diff
  std::map<std::string, const Json::Value*> actualMvMap;
  for (const auto& mv : actualMvs) actualMvMap[cs(mv, "name")] = &mv;
  Json::Value mvDiffs(Json::arrayValue);
  for (const auto& expected : expectedMvs) {
    auto amIt = actualMvMap.find(expected.name);
    if (amIt == actualMvMap.end()) {
      Json::Value d(Json::objectValue);
      d["name"] = expected.name;
      d["status"] = "missing";
      d["toTableDiff"] = Json::Value(Json::nullValue);
      d["selectDiff"] = Json::Value(Json::nullValue);
      mvDiffs.append(d);
      continue;
    }
    std::string actualQuery = cs(*amIt->second, "createTableQuery");
    std::string actualTo = ChDdl::extractMvToTable(actualQuery);
    Json::Value toTableDiff(Json::nullValue);
    if (!expected.toTable.empty() && !actualTo.empty() &&
        ChDdl::normalizeKey(expected.toTable) != ChDdl::normalizeKey(actualTo)) {
      toTableDiff = Json::Value(Json::objectValue);
      toTableDiff["expected"] = expected.toTable;
      toTableDiff["actual"] = actualTo;
    }
    std::string actualSelect = ChDdl::normalizeMvSelect(ChDdl::extractMvSelect(actualQuery));
    std::string expectedSelect = ChDdl::normalizeMvSelect(expected.selectBody);
    Json::Value selectDiff(Json::nullValue);
    if (!expectedSelect.empty() && !actualSelect.empty() && expectedSelect != actualSelect) {
      selectDiff = Json::Value(Json::objectValue);
      selectDiff["expected"] = expected.selectBody;
      selectDiff["actual"] = ChDdl::extractMvSelect(actualQuery);
    }
    bool hasDrift = !toTableDiff.isNull() || !selectDiff.isNull();
    Json::Value d(Json::objectValue);
    d["name"] = expected.name;
    d["status"] = hasDrift ? "drift" : "ok";
    d["toTableDiff"] = toTableDiff;
    d["selectDiff"] = selectDiff;
    mvDiffs.append(d);
  }
  std::set<std::string> expectedMvNames;
  for (const auto& mv : expectedMvs) expectedMvNames.insert(mv.name);
  Json::Value unexpectedMvs(Json::arrayValue);
  for (const auto& mv : actualMvs)
    if (!expectedMvNames.count(cs(mv, "name"))) unexpectedMvs.append(cs(mv, "name"));

  Json::Value root(Json::objectValue);
  root["database"] = currentDb;
  root["diffs"] = diffs;
  root["unexpectedTables"] = unexpectedTables;
  root["mvDiffs"] = mvDiffs;
  root["unexpectedMvs"] = unexpectedMvs;
  return root;
}

// 执行 DDL 文件（对齐 NestJS executeDdl）：逐语句执行 + clone 重写 + 末尾按 diff 自动补列
Json::Value ClickhouseService::executeDdl(const std::string& lang) {
  std::string content = readDdlFile(lang);
  std::string currentDb = ClickHouseClient::database();
  auto statements = ChDdl::splitSqlStatements(content);

  long total = static_cast<long>(statements.size());
  long executed = 0, skipped = 0;
  Json::Value warnings(Json::arrayValue), errors(Json::arrayValue);
  std::set<std::string> skippedCloneTables;

  auto pushError = [&](const std::string& sql, const std::string& err) {
    Json::Value e(Json::objectValue);
    e["sql"] = sql.size() > 200 ? sql.substr(0, 200) + "..." : sql;
    e["error"] = err;
    errors.append(e);
  };

  for (const auto& stmt : statements) {
    std::string targetDb = ChDdl::extractTargetDatabase(stmt);

    if (std::regex_search(stmt, std::regex(R"(^\s*CREATE\s+DATABASE\b)", std::regex::icase))) { skipped++; continue; }
    if (!targetDb.empty() && targetDb != currentDb) { skipped++; continue; }
    if (targetDb.empty()) { skipped++; continue; }

    std::smatch alterDbTable;
    if (std::regex_search(stmt, alterDbTable, std::regex(R"(ALTER\s+TABLE\s+(\w+\.\w+))", std::regex::icase)) &&
        skippedCloneTables.count(alterDbTable[1].str())) {
      skipped++;
      continue;
    }

    std::smatch cloneMatch;
    if (std::regex_search(stmt, cloneMatch,
                          std::regex(R"(CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+\.\w+)\s+AS\s+(\w+)\.(\w+))",
                                     std::regex::icase))) {
      std::string fullTarget = cloneMatch[1];
      std::string sourceKey = cloneMatch[2].str() + "." + cloneMatch[3].str();
      // 找源表完整建表语句
      std::string sourceStmt;
      for (const auto& s : statements) {
        std::smatch sm;
        if (std::regex_search(s, sm,
                              std::regex(R"(CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+\.\w+)\s*\()",
                                         std::regex::icase)) &&
            sm[1].str() == sourceKey) {
          sourceStmt = s;
          break;
        }
      }
      if (!sourceStmt.empty()) {
        std::string rewritten = std::regex_replace(sourceStmt, std::regex("\\b" + sourceKey + "\\b"), fullTarget);
        try {
          ClickHouseClient::command(rewritten);
          executed++;
        } catch (const std::exception& e) {
          std::cerr << "[clickhouse.executeDdl] clone " << e.what() << '\n';
          pushError(rewritten, e.what());
          skippedCloneTables.insert(fullTarget);
        }
        continue;
      }
      skipped++;
      skippedCloneTables.insert(fullTarget);
      warnings.append("跳过: DDL 中无 " + sourceKey + " 的完整建表定义");
      continue;
    }

    try {
      ClickHouseClient::command(stmt);
      executed++;
    } catch (const std::exception& e) {
      std::cerr << "[clickhouse.executeDdl] " << e.what() << '\n';
      pushError(stmt, e.what());
    }
  }

  // 自动补列（按 schema-diff 的 missing/drift 结果）
  Json::Value diff = getSchemaDiff(lang);
  for (const auto& td : diff["diffs"]) {
    if (td["status"].asString() == "missing") continue;
    std::string tableName = td["tableName"].asString();
    for (const auto& col : td["missingColumns"]) {
      std::string defaultClause;
      if (!col["defaultKind"].asString().empty())
        defaultClause = " " + col["defaultKind"].asString() + " " + col["defaultExpression"].asString();
      std::string alterSql = "ALTER TABLE `" + currentDb + "`.`" + tableName + "` ADD COLUMN IF NOT EXISTS `" +
                             col["name"].asString() + "` " + col["type"].asString() + defaultClause;
      total++;
      try {
        ClickHouseClient::command(alterSql);
        executed++;
      } catch (const std::exception& e) {
        std::cerr << "[clickhouse.executeDdl] addColumn " << e.what() << '\n';
        pushError(alterSql, e.what());
      }
    }
    for (const auto& tc : td["typeChanges"])
      warnings.append(tableName + "." + tc["name"].asString() + " 类型不一致(期望 " + tc["expected"].asString() +
                      ", 实际 " + tc["actual"].asString() + "), 需手动 MODIFY COLUMN");
    for (const auto& dc : td["defaultChanges"])
      warnings.append(tableName + "." + dc["name"].asString() + " 默认值不一致(期望 " + dc["expected"].asString() +
                      ", 实际 " + dc["actual"].asString() + "), 需手动 MODIFY COLUMN");
    if (!td["engineDiff"].isNull())
      warnings.append(tableName + " 引擎不一致(期望 " + td["engineDiff"]["expected"].asString() + ", 实际 " +
                      td["engineDiff"]["actual"].asString() + "), 需手动重建表");
    if (!td["sortingKeyDiff"].isNull())
      warnings.append(tableName + " 排序键不一致(期望 " + td["sortingKeyDiff"]["expected"].asString() + ", 实际 " +
                      td["sortingKeyDiff"]["actual"].asString() + "), 需手动重建表");
    if (!td["partitionKeyDiff"].isNull())
      warnings.append(tableName + " 分区键不一致(期望 " + td["partitionKeyDiff"]["expected"].asString() + ", 实际 " +
                      td["partitionKeyDiff"]["actual"].asString() + "), 需手动重建表");
    if (!td["ttlDiff"].isNull())
      warnings.append(tableName + " TTL 不一致(期望 " + td["ttlDiff"]["expected"].asString() + ", 实际 " +
                      td["ttlDiff"]["actual"].asString() + "), 需手动 MODIFY TTL");
    if (td["extraColumns"].size()) {
      std::string joined;
      for (const auto& ec : td["extraColumns"]) joined += (joined.empty() ? "" : ", ") + ec.asString();
      warnings.append(tableName + " 实际多出列 " + joined + "(DDL 未定义, 不自动删除)");
    }
  }

  for (const auto& mv : diff["mvDiffs"]) {
    std::string status = mv["status"].asString();
    if (status == "missing") {
      warnings.append("物化视图 " + mv["name"].asString() + " 缺失(DDL 有定义但库中没有), 需手动创建");
    } else if (status == "drift") {
      if (!mv["toTableDiff"].isNull())
        warnings.append("物化视图 " + mv["name"].asString() + " 目标表不一致(期望 " +
                        mv["toTableDiff"]["expected"].asString() + ", 实际 " +
                        mv["toTableDiff"]["actual"].asString() + "), 需手动重建");
      if (!mv["selectDiff"].isNull())
        warnings.append("物化视图 " + mv["name"].asString() + " SELECT 不一致, 需手动重建");
    }
  }
  if (diff["unexpectedTables"].size()) {
    std::string joined;
    for (const auto& t : diff["unexpectedTables"]) joined += (joined.empty() ? "" : ", ") + t.asString();
    warnings.append("DDL 外的额外表: " + joined + "(不自动删除)");
  }
  if (diff["unexpectedMvs"].size()) {
    std::string joined;
    for (const auto& t : diff["unexpectedMvs"]) joined += (joined.empty() ? "" : ", ") + t.asString();
    warnings.append("DDL 外的额外物化视图: " + joined + "(不自动删除)");
  }

  Json::Value root(Json::objectValue);
  root["total"] = static_cast<Json::Int64>(total);
  root["executed"] = static_cast<Json::Int64>(executed);
  root["skipped"] = static_cast<Json::Int64>(skipped);
  root["warnings"] = warnings;
  root["errors"] = errors;
  return root;
}
