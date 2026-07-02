package com.qadmin.modules.monitor.clickhouse;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import com.qadmin.common.ApiException;
import com.qadmin.config.AppProperties;
import com.qadmin.shared.ClickHouseService;
import org.springframework.stereotype.Service;

// ClickHouse 管理服务（对齐 NestJS modules/monitor/mon_clickhouse.service.ts）
// 8 个管理端点：tables/columns/data/create-sql/ddl-content/schema-snapshot/schema-diff/execute-ddl
// 另含 getOverview（dashboard 聚合用，CH 不可用时返回 connected:false 软降级，不抛 503）
// CH 不可用：除 getOverview/getDdlContent 外，依赖查询的端点经 ClickHouseService 抛 ClickHouseUnavailableException → HTTP 503
@Service
public class MonClickHouseService {

  private static final int LIMIT = 500;

  private final ClickHouseService clickhouse;
  private final AppProperties props;

  public MonClickHouseService(ClickHouseService clickhouse, AppProperties props) {
    this.clickhouse = clickhouse;
    this.props = props;
  }

  // ========== 验证 ==========

  private String validateTableName(String tableName) {
    List<Map<String, Object>> rows = clickhouse.query(
        "SELECT name FROM system.tables WHERE database = currentDatabase() AND name = {name:String}",
        Map.of("name", tableName == null ? "" : tableName));
    if (rows.isEmpty()) throw new ApiException("表不存在");
    return str(rows.get(0).get("name"));
  }

  private String validateColumnName(String tableName, String columnName) {
    List<Map<String, Object>> rows = clickhouse.query(
        "SELECT name FROM system.columns WHERE database = currentDatabase() AND table = {t:String} AND name = {n:String}",
        Map.of("t", tableName, "n", columnName == null ? "" : columnName));
    if (rows.isEmpty()) throw new ApiException("列不存在");
    return str(rows.get(0).get("name"));
  }

  // ========== 表概览 ==========

  public List<Map<String, Object>> getTables() {
    List<Map<String, Object>> tables = clickhouse.query(
        "SELECT name AS tableName, engine, total_rows AS totalRows, total_bytes AS totalBytes, "
            + "partition_key AS partitionKey, sorting_key AS sortingKey, primary_key AS primaryKey, "
            + "metadata_modification_time AS metadataModificationTime "
            + "FROM system.tables WHERE database = currentDatabase() "
            + "AND engine NOT IN ('MaterializedView', 'View') ORDER BY name");
    List<Map<String, Object>> parts = clickhouse.query(
        "SELECT table AS tableName, count() AS partitionCount, sum(rows) AS activeRows, "
            + "sum(bytes_on_disk) AS diskBytes, min(min_date) AS minDate, max(max_date) AS maxDate "
            + "FROM system.parts WHERE database = currentDatabase() AND active = 1 "
            + "GROUP BY table ORDER BY table");

    Map<String, Map<String, Object>> partsMap = new LinkedHashMap<>();
    for (Map<String, Object> p : parts) partsMap.put(str(p.get("tableName")), p);

    List<Map<String, Object>> result = new ArrayList<>();
    for (Map<String, Object> t : tables) {
      Map<String, Object> p = partsMap.get(str(t.get("tableName")));
      Map<String, Object> row = new LinkedHashMap<>();
      row.put("tableName", t.get("tableName"));
      row.put("engine", t.get("engine"));
      row.put("totalRows", num(t.get("totalRows")));
      row.put("totalBytes", num(t.get("totalBytes")));
      row.put("partitionKey", t.get("partitionKey"));
      row.put("sortingKey", t.get("sortingKey"));
      row.put("primaryKey", t.get("primaryKey"));
      row.put("metadataModificationTime", t.get("metadataModificationTime"));
      row.put("partitionCount", p != null ? num(p.get("partitionCount")) : 0L);
      row.put("activeRows", p != null ? num(p.get("activeRows")) : 0L);
      row.put("diskBytes", p != null ? num(p.get("diskBytes")) : 0L);
      row.put("minDate", p != null ? strOr(p.get("minDate"), "") : "");
      row.put("maxDate", p != null ? strOr(p.get("maxDate"), "") : "");
      result.add(row);
    }
    return result;
  }

  // ========== Dashboard 概览（CH 不可用软降级，返回 connected:false，不抛 503）==========

  public Map<String, Object> getOverview() {
    if (!clickhouse.isAvailable()) return unavailableOverview();
    try {
      List<Map<String, Object>> meta = clickhouse.query(
          "SELECT version() AS version, toString(uptime()) AS uptime, currentDatabase() AS db");
      List<Map<String, Object>> parts = clickhouse.query(
          "SELECT table AS tableName, sum(rows) AS rows, sum(bytes_on_disk) AS bytes "
              + "FROM system.parts WHERE database = currentDatabase() AND active = 1 "
              + "GROUP BY table ORDER BY bytes DESC");

      long totalRows = 0;
      long totalBytes = 0;
      for (Map<String, Object> p : parts) {
        totalRows += num(p.get("rows"));
        totalBytes += num(p.get("bytes"));
      }
      long uptimeSeconds = meta.isEmpty() ? 0 : num(meta.get(0).get("uptime"));
      long days = uptimeSeconds / 86400;
      long hours = (uptimeSeconds % 86400) / 3600;
      long minutes = (uptimeSeconds % 3600) / 60;

      List<Map<String, Object>> topTables = new ArrayList<>();
      for (int i = 0; i < Math.min(5, parts.size()); i++) {
        Map<String, Object> p = parts.get(i);
        Map<String, Object> tt = new LinkedHashMap<>();
        tt.put("tableName", p.get("tableName"));
        tt.put("rows", num(p.get("rows")));
        tt.put("bytes", num(p.get("bytes")));
        topTables.add(tt);
      }

      Map<String, Object> r = new LinkedHashMap<>();
      r.put("connected", true);
      r.put("version", meta.isEmpty() ? "" : strOr(meta.get(0).get("version"), ""));
      r.put("database", meta.isEmpty() ? "" : strOr(meta.get(0).get("db"), ""));
      r.put("uptime", days + "天" + hours + "小时" + minutes + "分钟");
      r.put("tableCount", parts.size());
      r.put("totalRows", totalRows);
      r.put("totalBytes", totalBytes);
      r.put("topTables", topTables);
      return r;
    } catch (Exception e) {
      return unavailableOverview();
    }
  }

  private Map<String, Object> unavailableOverview() {
    Map<String, Object> r = new LinkedHashMap<>();
    r.put("connected", false);
    r.put("version", "");
    r.put("database", "");
    r.put("uptime", "");
    r.put("tableCount", 0);
    r.put("totalRows", 0L);
    r.put("totalBytes", 0L);
    r.put("topTables", new ArrayList<>());
    return r;
  }

  // ========== 列信息 ==========

  public List<Map<String, Object>> getColumns(String tableName) {
    String safe = validateTableName(tableName);
    return clickhouse.query(
        "SELECT name AS columnName, type AS columnType, default_kind AS defaultKind, "
            + "default_expression AS defaultExpression, comment, is_in_sorting_key AS isInSortingKey, "
            + "is_in_primary_key AS isInPrimaryKey, is_in_partition_key AS isInPartitionKey "
            + "FROM system.columns WHERE database = currentDatabase() AND table = {t:String} ORDER BY position",
        Map.of("t", safe));
  }

  // ========== 数据浏览 ==========

  public Map<String, Object> getTableData(String tableName, int pageNum, int pageSize,
                                          String filterColumn, String filterValue, String filterMode,
                                          String orderByColumn, String isAsc) {
    String safe = validateTableName(tableName);

    List<Map<String, Object>> tableInfo = clickhouse.query(
        "SELECT sorting_key AS sortingKey FROM system.tables WHERE database = currentDatabase() AND name = {t:String}",
        Map.of("t", safe));

    String whereClause = "";
    Map<String, Object> params = new LinkedHashMap<>();
    if (filterColumn != null && !filterColumn.isEmpty() && filterValue != null && !filterValue.isEmpty()) {
      String safeCol = validateColumnName(safe, filterColumn);
      if ("exact".equals(filterMode)) {
        whereClause = "WHERE `" + safeCol + "` = {filterVal:String}";
        params.put("filterVal", filterValue);
      } else {
        whereClause = "WHERE toString(`" + safeCol + "`) LIKE {filterVal:String}";
        params.put("filterVal", "%" + filterValue + "%");
      }
    }

    String orderClause = "";
    if (orderByColumn != null && !orderByColumn.isEmpty()) {
      String safeOrderCol = validateColumnName(safe, orderByColumn);
      String direction = "ascending".equals(isAsc) ? "ASC" : "DESC";
      orderClause = "ORDER BY `" + safeOrderCol + "` " + direction;
    } else if (!tableInfo.isEmpty() && !str(tableInfo.get(0).get("sortingKey")).isEmpty()) {
      orderClause = "ORDER BY " + str(tableInfo.get(0).get("sortingKey"));
    }

    int take = pageSize > 0 ? pageSize : LIMIT;
    int skip = pageNum > 0 ? (pageNum - 1) * take : 0;

    List<Map<String, Object>> countRows = clickhouse.query(
        "SELECT count() AS total FROM `" + safe + "` " + whereClause, params);

    Map<String, Object> dataParams = new LinkedHashMap<>(params);
    dataParams.put("lim", take);
    dataParams.put("off", skip);
    List<Map<String, Object>> rows = clickhouse.query(
        "SELECT * FROM `" + safe + "` " + whereClause + " " + orderClause + " LIMIT {lim:UInt32} OFFSET {off:UInt32}",
        dataParams);

    long total = countRows.isEmpty() ? 0 : num(countRows.get(0).get("total"));

    List<String> columns = new ArrayList<>();
    if (!rows.isEmpty()) {
      columns.addAll(rows.get(0).keySet());
    } else {
      List<Map<String, Object>> colResult = clickhouse.query(
          "SELECT name AS columnName FROM system.columns WHERE database = currentDatabase() AND table = {t:String} ORDER BY position",
          Map.of("t", safe));
      for (Map<String, Object> c : colResult) columns.add(str(c.get("columnName")));
    }

    Map<String, Object> result = new LinkedHashMap<>();
    result.put("rows", rows);
    result.put("total", total);
    result.put("columns", columns);
    return result;
  }

  // ========== 建表语句 ==========

  public Map<String, Object> getCreateSql(String tableName) {
    String safe = validateTableName(tableName);
    List<Map<String, Object>> rows = clickhouse.query("SHOW CREATE TABLE `" + safe + "`");
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("tableName", safe);
    result.put("createSql", rows.isEmpty() ? "" : strOr(rows.get(0).get("statement"), ""));
    return result;
  }

  // ========== DDL 文件 ==========

  private String readDdlFile() {
    String dir = props.getClickhouseDdlDir();
    if (dir == null || dir.isBlank()) {
      // 默认按 cwd 推导（server_java cwd 在 servers_ref/server_java，比根级后端多一层 ../）
      dir = Paths.get(System.getProperty("user.dir"), "..", "..", "server_data", "shared", "clickhouse").toString();
    }
    Path ddlPath = Paths.get(dir, "clickhouse_ddl.sql");
    try {
      String raw = Files.readString(ddlPath, StandardCharsets.UTF_8);
      // DDL 用 __DB__ 占位模板，按当前库名替换
      return raw.replace("__DB__", props.getClickhouseDatabase());
    } catch (IOException e) {
      throw new ApiException("clickhouse_ddl.sql 文件不存在");
    }
  }

  public Map<String, Object> getDdlContent() {
    String content = readDdlFile();
    Map<String, Object> r = new LinkedHashMap<>();
    r.put("content", content);
    r.put("database", props.getClickhouseDatabase());
    return r;
  }

  // ========== 执行 DDL ==========

  public Map<String, Object> executeDdl() {
    String content = readDdlFile();
    String currentDb = props.getClickhouseDatabase();
    List<String> statements = splitSqlStatements(content);

    int total = statements.size();
    int executed = 0;
    int skipped = 0;
    List<String> warnings = new ArrayList<>();
    List<Map<String, Object>> errors = new ArrayList<>();
    Set<String> skippedCloneTables = new HashSet<>();

    for (String stmt : statements) {
      String targetDb = extractTargetDatabase(stmt);

      if (Pattern.compile("^\\s*CREATE\\s+DATABASE\\b", Pattern.CASE_INSENSITIVE).matcher(stmt).find()) { skipped++; continue; }
      if (targetDb != null && !targetDb.equals(currentDb)) { skipped++; continue; }
      if (targetDb == null) { skipped++; continue; }

      Matcher alterDbTable = Pattern.compile("ALTER\\s+TABLE\\s+(\\w+\\.\\w+)", Pattern.CASE_INSENSITIVE).matcher(stmt);
      if (alterDbTable.find() && skippedCloneTables.contains(alterDbTable.group(1))) { skipped++; continue; }

      Matcher cloneMatch = Pattern.compile("CREATE\\s+TABLE\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?(\\w+\\.\\w+)\\s+AS\\s+(\\w+)\\.(\\w+)", Pattern.CASE_INSENSITIVE).matcher(stmt);
      if (cloneMatch.find()) {
        String fullTarget = cloneMatch.group(1);
        String sourceDb = cloneMatch.group(2);
        String sourceTable = cloneMatch.group(3);
        String sourceKey = sourceDb + "." + sourceTable;
        String sourceStmt = null;
        for (String s : statements) {
          Matcher m = Pattern.compile("CREATE\\s+TABLE\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?(\\w+\\.\\w+)\\s*\\(", Pattern.CASE_INSENSITIVE).matcher(s);
          if (m.find() && m.group(1).equals(sourceKey)) { sourceStmt = s; break; }
        }
        if (sourceStmt != null) {
          String rewritten = sourceStmt.replaceFirst("\\b" + Pattern.quote(sourceDb + "." + sourceTable) + "\\b", Matcher.quoteReplacement(fullTarget));
          try {
            clickhouse.command(rewritten);
            executed++;
          } catch (Exception e) {
            errors.add(errEntry(rewritten, e));
            skippedCloneTables.add(fullTarget);
          }
          continue;
        }
        skipped++;
        skippedCloneTables.add(fullTarget);
        warnings.add("跳过: DDL 中无 " + sourceKey + " 的完整建表定义");
        continue;
      }

      try {
        clickhouse.command(stmt);
        executed++;
      } catch (Exception e) {
        errors.add(errEntry(stmt, e));
      }
    }

    // 自动补列
    Map<String, Object> diff = getSchemaDiff();
    @SuppressWarnings("unchecked")
    List<Map<String, Object>> diffs = (List<Map<String, Object>>) diff.get("diffs");
    for (Map<String, Object> td : diffs) {
      if ("missing".equals(td.get("status"))) continue;
      String tableName = str(td.get("tableName"));
      @SuppressWarnings("unchecked")
      List<Map<String, Object>> missingColumns = (List<Map<String, Object>>) td.get("missingColumns");
      for (Map<String, Object> col : missingColumns) {
        String defaultKind = str(col.get("defaultKind"));
        String defaultExpression = str(col.get("defaultExpression"));
        String defaultClause = !defaultKind.isEmpty() ? " " + defaultKind + " " + defaultExpression : "";
        String alterSql = "ALTER TABLE `" + currentDb + "`.`" + tableName + "` ADD COLUMN IF NOT EXISTS `"
            + str(col.get("name")) + "` " + str(col.get("type")) + defaultClause;
        total++;
        try {
          clickhouse.command(alterSql);
          executed++;
        } catch (Exception e) {
          errors.add(errEntry(alterSql, e));
        }
      }
      collectDriftWarnings(td, warnings);
    }

    @SuppressWarnings("unchecked")
    List<Map<String, Object>> mvDiffs = (List<Map<String, Object>>) diff.get("mvDiffs");
    for (Map<String, Object> mv : mvDiffs) {
      String name = str(mv.get("name"));
      if ("missing".equals(mv.get("status"))) {
        warnings.add("物化视图 " + name + " 缺失(DDL 有定义但库中没有), 需手动创建");
      } else if ("drift".equals(mv.get("status"))) {
        if (mv.get("toTableDiff") != null) {
          Map<?, ?> d = (Map<?, ?>) mv.get("toTableDiff");
          warnings.add("物化视图 " + name + " 目标表不一致(期望 " + d.get("expected") + ", 实际 " + d.get("actual") + "), 需手动重建");
        }
        if (mv.get("selectDiff") != null) warnings.add("物化视图 " + name + " SELECT 不一致, 需手动重建");
      }
    }
    @SuppressWarnings("unchecked")
    List<String> unexpectedTables = (List<String>) diff.get("unexpectedTables");
    if (!unexpectedTables.isEmpty()) warnings.add("DDL 外的额外表: " + String.join(", ", unexpectedTables) + "(不自动删除)");
    @SuppressWarnings("unchecked")
    List<String> unexpectedMvs = (List<String>) diff.get("unexpectedMvs");
    if (!unexpectedMvs.isEmpty()) warnings.add("DDL 外的额外物化视图: " + String.join(", ", unexpectedMvs) + "(不自动删除)");

    Map<String, Object> result = new LinkedHashMap<>();
    result.put("total", total);
    result.put("executed", executed);
    result.put("skipped", skipped);
    result.put("warnings", warnings);
    result.put("errors", errors);
    return result;
  }

  @SuppressWarnings("unchecked")
  private void collectDriftWarnings(Map<String, Object> td, List<String> warnings) {
    String tableName = str(td.get("tableName"));
    for (Map<String, Object> tc : (List<Map<String, Object>>) td.get("typeChanges")) {
      warnings.add(tableName + "." + tc.get("name") + " 类型不一致(期望 " + tc.get("expected") + ", 实际 " + tc.get("actual") + "), 需手动 MODIFY COLUMN");
    }
    for (Map<String, Object> dc : (List<Map<String, Object>>) td.get("defaultChanges")) {
      warnings.add(tableName + "." + dc.get("name") + " 默认值不一致(期望 " + dc.get("expected") + ", 实际 " + dc.get("actual") + "), 需手动 MODIFY COLUMN");
    }
    addDiffWarning(td.get("engineDiff"), tableName, "引擎不一致", "需手动重建表", warnings);
    addDiffWarning(td.get("sortingKeyDiff"), tableName, "排序键不一致", "需手动重建表", warnings);
    addDiffWarning(td.get("partitionKeyDiff"), tableName, "分区键不一致", "需手动重建表", warnings);
    addDiffWarning(td.get("ttlDiff"), tableName, "TTL 不一致", "需手动 MODIFY TTL", warnings);
    List<String> extraColumns = (List<String>) td.get("extraColumns");
    if (!extraColumns.isEmpty()) warnings.add(tableName + " 实际多出列 " + String.join(", ", extraColumns) + "(DDL 未定义, 不自动删除)");
  }

  private void addDiffWarning(Object diffObj, String tableName, String what, String advice, List<String> warnings) {
    if (diffObj == null) return;
    Map<?, ?> d = (Map<?, ?>) diffObj;
    warnings.add(tableName + " " + what + "(期望 " + d.get("expected") + ", 实际 " + d.get("actual") + "), " + advice);
  }

  private Map<String, Object> errEntry(String sql, Exception e) {
    Map<String, Object> m = new LinkedHashMap<>();
    m.put("sql", sql.length() > 200 ? sql.substring(0, 200) + "..." : sql);
    m.put("error", e.getMessage());
    return m;
  }

  // ========== Schema 快照 ==========

  public Map<String, Object> getSchemaSnapshot() {
    List<Map<String, Object>> tables = clickhouse.query(
        "SELECT name AS tableName, engine, engine_full AS engineFull, partition_key AS partitionKey, "
            + "sorting_key AS sortingKey, primary_key AS primaryKey, sampling_key AS samplingKey, "
            + "create_table_query AS createTableQuery FROM system.tables "
            + "WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View') ORDER BY name");
    List<Map<String, Object>> allColumns = clickhouse.query(
        "SELECT table AS tableName, name, type, default_kind AS defaultKind, default_expression AS defaultExpression "
            + "FROM system.columns WHERE database = currentDatabase() ORDER BY table, position");

    Map<String, List<Map<String, Object>>> columnsByTable = new LinkedHashMap<>();
    for (Map<String, Object> col : allColumns) {
      columnsByTable.computeIfAbsent(str(col.get("tableName")), k -> new ArrayList<>()).add(Map.of(
          "name", strOr(col.get("name"), ""), "type", strOr(col.get("type"), ""),
          "defaultKind", strOr(col.get("defaultKind"), ""), "defaultExpression", strOr(col.get("defaultExpression"), "")));
    }

    Pattern ttlPattern = Pattern.compile("TTL\\s+(.+?)(?:\\s+SETTINGS|\\s*$)", Pattern.CASE_INSENSITIVE | Pattern.DOTALL);
    List<Map<String, Object>> tableList = new ArrayList<>();
    for (Map<String, Object> t : tables) {
      String createQuery = strOr(t.get("createTableQuery"), "");
      Matcher tm = ttlPattern.matcher(createQuery);
      Map<String, Object> row = new LinkedHashMap<>();
      row.put("tableName", t.get("tableName"));
      row.put("engine", t.get("engine"));
      row.put("engineFull", t.get("engineFull"));
      row.put("partitionKey", t.get("partitionKey"));
      row.put("sortingKey", t.get("sortingKey"));
      row.put("primaryKey", t.get("primaryKey"));
      row.put("samplingKey", t.get("samplingKey"));
      row.put("ttlExpression", tm.find() ? tm.group(1).trim() : "");
      row.put("columns", columnsByTable.getOrDefault(str(t.get("tableName")), new ArrayList<>()));
      row.put("createTableSql", createQuery);
      tableList.add(row);
    }

    Map<String, Object> result = new LinkedHashMap<>();
    result.put("database", props.getClickhouseDatabase());
    result.put("tables", tableList);
    return result;
  }

  // ========== Schema Diff ==========

  public Map<String, Object> getSchemaDiff() {
    String content = readDdlFile();
    String currentDb = props.getClickhouseDatabase();

    Map<String, ParsedTable> expectedTables = parseDdlForDatabase(content, currentDb);
    List<ParsedMaterializedView> expectedMvs = parseDdlMaterializedViews(content, currentDb);

    List<Map<String, Object>> actualTables = clickhouse.query(
        "SELECT name, engine, engine_full AS engineFull, partition_key AS partitionKey, "
            + "sorting_key AS sortingKey, create_table_query AS createTableQuery FROM system.tables "
            + "WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View')");
    List<Map<String, Object>> actualColumns = clickhouse.query(
        "SELECT table, name, type, default_kind AS defaultKind, default_expression AS defaultExpression "
            + "FROM system.columns WHERE database = currentDatabase() ORDER BY table, position");
    List<Map<String, Object>> actualMvs = clickhouse.query(
        "SELECT name, create_table_query AS createTableQuery FROM system.tables "
            + "WHERE database = currentDatabase() AND engine = 'MaterializedView'");

    Map<String, Map<String, Object>> actualTableMap = new LinkedHashMap<>();
    for (Map<String, Object> t : actualTables) actualTableMap.put(str(t.get("name")), t);
    Map<String, List<Map<String, Object>>> actualColMap = new LinkedHashMap<>();
    for (Map<String, Object> col : actualColumns) {
      actualColMap.computeIfAbsent(str(col.get("table")), k -> new ArrayList<>()).add(col);
    }

    List<Map<String, Object>> diffs = new ArrayList<>();
    for (Map.Entry<String, ParsedTable> entry : expectedTables.entrySet()) {
      String tableName = entry.getKey();
      ParsedTable expected = entry.getValue();
      Map<String, Object> actualTable = actualTableMap.get(tableName);
      if (actualTable == null) {
        Map<String, Object> d = new LinkedHashMap<>();
        d.put("tableName", tableName);
        d.put("status", "missing");
        d.put("missingColumns", columnsToMaps(expected.columns));
        d.put("typeChanges", new ArrayList<>());
        d.put("defaultChanges", new ArrayList<>());
        d.put("extraColumns", new ArrayList<>());
        d.put("engineDiff", null);
        d.put("sortingKeyDiff", null);
        d.put("partitionKeyDiff", null);
        d.put("ttlDiff", null);
        diffs.add(d);
        continue;
      }

      List<Map<String, Object>> actualCols = actualColMap.getOrDefault(tableName, new ArrayList<>());
      Map<String, Map<String, Object>> actualColByName = new LinkedHashMap<>();
      for (Map<String, Object> c : actualCols) actualColByName.put(str(c.get("name")), c);

      List<Map<String, Object>> missingColumns = new ArrayList<>();
      List<Map<String, Object>> typeChanges = new ArrayList<>();
      List<Map<String, Object>> defaultChanges = new ArrayList<>();

      for (ParsedColumn expCol : expected.columns) {
        Map<String, Object> actual = actualColByName.get(expCol.name);
        if (actual == null) {
          missingColumns.add(columnToMap(expCol));
        } else {
          if (!normalizeType(expCol.type).equals(normalizeType(strOr(actual.get("type"), "")))) {
            typeChanges.add(change(expCol.name, expCol.type, strOr(actual.get("type"), "")));
          }
          String expDef = joinNonEmpty(expCol.defaultKind, expCol.defaultExpression);
          String actDef = joinNonEmpty(strOr(actual.get("defaultKind"), ""), strOr(actual.get("defaultExpression"), ""));
          if (!normalizeDefault(expDef).equals(normalizeDefault(actDef))) {
            defaultChanges.add(change(expCol.name, expDef.isEmpty() ? "(none)" : expDef, actDef.isEmpty() ? "(none)" : actDef));
          }
        }
      }

      Set<String> expectedColNames = new HashSet<>();
      for (ParsedColumn c : expected.columns) expectedColNames.add(c.name);
      List<String> extraColumns = new ArrayList<>();
      for (Map<String, Object> c : actualCols) if (!expectedColNames.contains(str(c.get("name")))) extraColumns.add(str(c.get("name")));

      String actualEnginePart = extractEnginePart(strOr(actualTable.get("engineFull"), ""));
      Map<String, Object> engineDiff = !normalizeEngine(expected.engineFull).equals(normalizeEngine(actualEnginePart))
          ? change(null, expected.engineFull, actualEnginePart) : null;
      String actualSorting = strOr(actualTable.get("sortingKey"), "");
      Map<String, Object> sortingKeyDiff = (!expected.sortingKey.isEmpty() && !normalizeKey(expected.sortingKey).equals(normalizeKey(actualSorting)))
          ? change(null, expected.sortingKey, actualSorting) : null;
      String actualPartition = strOr(actualTable.get("partitionKey"), "");
      Map<String, Object> partitionKeyDiff = (!expected.partitionKey.isEmpty() && !normalizeKey(expected.partitionKey).equals(normalizeKey(actualPartition)))
          ? change(null, expected.partitionKey, actualPartition) : null;

      String actualTtl = extractTtlFromCreateQuery(strOr(actualTable.get("createTableQuery"), ""));
      Map<String, Object> ttlDiff = ((!expected.ttl.isEmpty() || !actualTtl.isEmpty()) && !normalizeTtl(expected.ttl).equals(normalizeTtl(actualTtl)))
          ? change(null, expected.ttl.isEmpty() ? "(none)" : expected.ttl, actualTtl.isEmpty() ? "(none)" : actualTtl) : null;

      boolean hasDrift = !missingColumns.isEmpty() || !typeChanges.isEmpty() || !defaultChanges.isEmpty()
          || !extraColumns.isEmpty() || engineDiff != null || sortingKeyDiff != null || partitionKeyDiff != null || ttlDiff != null;
      Map<String, Object> d = new LinkedHashMap<>();
      d.put("tableName", tableName);
      d.put("status", hasDrift ? "drift" : "ok");
      d.put("missingColumns", missingColumns);
      d.put("typeChanges", typeChanges);
      d.put("defaultChanges", defaultChanges);
      d.put("extraColumns", extraColumns);
      d.put("engineDiff", engineDiff);
      d.put("sortingKeyDiff", sortingKeyDiff);
      d.put("partitionKeyDiff", partitionKeyDiff);
      d.put("ttlDiff", ttlDiff);
      diffs.add(d);
    }

    Set<String> expectedNames = new HashSet<>(expectedTables.keySet());
    List<String> unexpectedTables = new ArrayList<>();
    for (Map<String, Object> t : actualTables) if (!expectedNames.contains(str(t.get("name")))) unexpectedTables.add(str(t.get("name")));

    Map<String, Map<String, Object>> actualMvMap = new LinkedHashMap<>();
    for (Map<String, Object> mv : actualMvs) actualMvMap.put(str(mv.get("name")), mv);
    List<Map<String, Object>> mvDiffs = new ArrayList<>();
    for (ParsedMaterializedView expected : expectedMvs) {
      Map<String, Object> actual = actualMvMap.get(expected.name);
      if (actual == null) {
        Map<String, Object> d = new LinkedHashMap<>();
        d.put("name", expected.name);
        d.put("status", "missing");
        d.put("toTableDiff", null);
        d.put("selectDiff", null);
        mvDiffs.add(d);
        continue;
      }
      String createQuery = strOr(actual.get("createTableQuery"), "");
      String actualTo = extractMvToTable(createQuery);
      Map<String, Object> toTableDiff = (!expected.toTable.isEmpty() && !actualTo.isEmpty() && !normalizeKey(expected.toTable).equals(normalizeKey(actualTo)))
          ? change(null, expected.toTable, actualTo) : null;
      String actualSelect = normalizeMvSelect(extractMvSelect(createQuery));
      String expectedSelect = normalizeMvSelect(expected.selectBody);
      Map<String, Object> selectDiff = (!expectedSelect.isEmpty() && !actualSelect.isEmpty() && !expectedSelect.equals(actualSelect))
          ? change(null, expected.selectBody, extractMvSelect(createQuery)) : null;
      boolean hasDrift = toTableDiff != null || selectDiff != null;
      Map<String, Object> d = new LinkedHashMap<>();
      d.put("name", expected.name);
      d.put("status", hasDrift ? "drift" : "ok");
      d.put("toTableDiff", toTableDiff);
      d.put("selectDiff", selectDiff);
      mvDiffs.add(d);
    }

    Set<String> expectedMvNames = new HashSet<>();
    for (ParsedMaterializedView mv : expectedMvs) expectedMvNames.add(mv.name);
    List<String> unexpectedMvs = new ArrayList<>();
    for (Map<String, Object> mv : actualMvs) if (!expectedMvNames.contains(str(mv.get("name")))) unexpectedMvs.add(str(mv.get("name")));

    Map<String, Object> result = new LinkedHashMap<>();
    result.put("database", currentDb);
    result.put("diffs", diffs);
    result.put("unexpectedTables", unexpectedTables);
    result.put("mvDiffs", mvDiffs);
    result.put("unexpectedMvs", unexpectedMvs);
    return result;
  }

  // ========== 工具 ==========

  private Map<String, Object> change(String name, String expected, String actual) {
    Map<String, Object> m = new LinkedHashMap<>();
    if (name != null) m.put("name", name);
    m.put("expected", expected);
    m.put("actual", actual);
    return m;
  }

  private Map<String, Object> columnToMap(ParsedColumn c) {
    Map<String, Object> m = new LinkedHashMap<>();
    m.put("name", c.name);
    m.put("type", c.type);
    m.put("defaultKind", c.defaultKind);
    m.put("defaultExpression", c.defaultExpression);
    return m;
  }

  private List<Map<String, Object>> columnsToMaps(List<ParsedColumn> cols) {
    List<Map<String, Object>> list = new ArrayList<>();
    for (ParsedColumn c : cols) list.add(columnToMap(c));
    return list;
  }

  private static String str(Object o) {
    return o == null ? "" : String.valueOf(o);
  }

  private static String strOr(Object o, String fallback) {
    return o == null ? fallback : String.valueOf(o);
  }

  // CH JSONEachRow 下 UInt64/计数等可能是字符串或数字，统一转 long
  private static long num(Object o) {
    if (o == null) return 0;
    if (o instanceof Number n) return n.longValue();
    try {
      String s = String.valueOf(o).trim();
      if (s.isEmpty()) return 0;
      return (long) Double.parseDouble(s);
    } catch (NumberFormatException e) {
      return 0;
    }
  }

  private static String joinNonEmpty(String a, String b) {
    List<String> parts = new ArrayList<>();
    if (a != null && !a.isEmpty()) parts.add(a);
    if (b != null && !b.isEmpty()) parts.add(b);
    return String.join(" ", parts);
  }

  // ========== SQL 语句拆分（对齐 NestJS splitSqlStatements，含引号/注释状态机）==========

  static List<String> splitSqlStatements(String sql) {
    List<String> statements = new ArrayList<>();
    StringBuilder current = new StringBuilder();
    boolean inSingleQuote = false, inDoubleQuote = false, inBacktick = false, inLineComment = false, inBlockComment = false;

    for (int i = 0; i < sql.length(); i++) {
      char ch = sql.charAt(i);
      char next = i + 1 < sql.length() ? sql.charAt(i + 1) : '\0';

      if (inLineComment) { if (ch == '\n') inLineComment = false; continue; }
      if (inBlockComment) { if (ch == '*' && next == '/') { i++; inBlockComment = false; } continue; }
      if (inSingleQuote) {
        current.append(ch);
        if (ch == '\\') { current.append(next); i++; }
        else if (ch == '\'' && next == '\'') { current.append('\''); i++; }
        else if (ch == '\'') inSingleQuote = false;
        continue;
      }
      if (inDoubleQuote) { current.append(ch); if (ch == '"') inDoubleQuote = false; continue; }
      if (inBacktick) { current.append(ch); if (ch == '`') inBacktick = false; continue; }

      if (ch == '-' && next == '-') { inLineComment = true; i++; continue; }
      if (ch == '/' && next == '*') { inBlockComment = true; i++; continue; }
      if (ch == '\'') { inSingleQuote = true; current.append(ch); continue; }
      if (ch == '"') { inDoubleQuote = true; current.append(ch); continue; }
      if (ch == '`') { inBacktick = true; current.append(ch); continue; }

      if (ch == ';') {
        String trimmed = current.toString().trim();
        if (!trimmed.isEmpty()) statements.add(trimmed);
        current.setLength(0);
        continue;
      }
      current.append(ch);
    }
    String trimmed = current.toString().trim();
    if (!trimmed.isEmpty()) statements.add(trimmed);
    return statements;
  }

  private static String extractTargetDatabase(String sql) {
    Matcher m = Pattern.compile("CREATE\\s+TABLE\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?(\\w+)\\.", Pattern.CASE_INSENSITIVE).matcher(sql);
    if (m.find()) return m.group(1);
    m = Pattern.compile("ALTER\\s+TABLE\\s+(\\w+)\\.", Pattern.CASE_INSENSITIVE).matcher(sql);
    if (m.find()) return m.group(1);
    m = Pattern.compile("CREATE\\s+MATERIALIZED\\s+VIEW\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?(\\w+)\\.", Pattern.CASE_INSENSITIVE).matcher(sql);
    if (m.find()) return m.group(1);
    return null;
  }

  // ========== DDL 文件解析（对齐 NestJS parseDdlForDatabase）==========

  private static final class ParsedColumn {
    final String name, type, defaultKind, defaultExpression;
    ParsedColumn(String name, String type, String defaultKind, String defaultExpression) {
      this.name = name; this.type = type; this.defaultKind = defaultKind; this.defaultExpression = defaultExpression;
    }
  }

  private static final class ParsedTable {
    final List<ParsedColumn> columns;
    final String engineFull, partitionKey, sortingKey, ttl;
    ParsedTable(List<ParsedColumn> columns, String engineFull, String partitionKey, String sortingKey, String ttl) {
      this.columns = columns; this.engineFull = engineFull; this.partitionKey = partitionKey; this.sortingKey = sortingKey; this.ttl = ttl;
    }
  }

  private static final class ParsedMaterializedView {
    final String name, toTable, selectBody;
    ParsedMaterializedView(String name, String toTable, String selectBody) {
      this.name = name; this.toTable = toTable; this.selectBody = selectBody;
    }
  }

  private Map<String, ParsedTable> parseDdlForDatabase(String content, String targetDb) {
    List<String> statements = splitSqlStatements(content);
    Map<String, ParsedTable> allDefs = new LinkedHashMap<>();
    Map<String, String> clones = new LinkedHashMap<>();

    for (String stmt : statements) {
      if (Pattern.compile("^\\s*CREATE\\s+DATABASE\\b", Pattern.CASE_INSENSITIVE).matcher(stmt).find()) continue;
      if (Pattern.compile("^\\s*CREATE\\s+MATERIALIZED\\s+VIEW\\b", Pattern.CASE_INSENSITIVE).matcher(stmt).find()) continue;

      Matcher cloneMatch = Pattern.compile("CREATE\\s+TABLE\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?(\\w+)\\.(\\w+)\\s+AS\\s+(\\w+)\\.(\\w+)", Pattern.CASE_INSENSITIVE).matcher(stmt);
      if (cloneMatch.find()) {
        clones.put(cloneMatch.group(1) + "." + cloneMatch.group(2), cloneMatch.group(3) + "." + cloneMatch.group(4));
        continue;
      }

      Matcher createMatch = Pattern.compile("CREATE\\s+TABLE\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?(\\w+)\\.(\\w+)\\s*\\(", Pattern.CASE_INSENSITIVE).matcher(stmt);
      if (createMatch.find()) {
        String fullKey = createMatch.group(1) + "." + createMatch.group(2);
        List<ParsedColumn> columns = parseCreateTableColumns(stmt);
        String engineFull = extractEngineFullFromDdl(stmt);
        String partitionKey = extractClauseBetween(stmt, "PARTITION BY", List.of("ORDER BY", "PRIMARY KEY", "TTL", "SETTINGS"));
        String sortingKey = extractClauseBetween(stmt, "ORDER BY", List.of("TTL", "SETTINGS", "SAMPLE BY"));
        String ttl = extractClauseBetween(stmt, "TTL", List.of("SETTINGS"));
        allDefs.put(fullKey, new ParsedTable(columns, engineFull, partitionKey, sortingKey, ttl));
        continue;
      }

      Matcher alterMatch = Pattern.compile("ALTER\\s+TABLE\\s+(\\w+)\\.(\\w+)\\s+ADD\\s+COLUMN\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?", Pattern.CASE_INSENSITIVE).matcher(stmt);
      if (alterMatch.find()) {
        String fullKey = alterMatch.group(1) + "." + alterMatch.group(2);
        String rest = stmt.substring(alterMatch.end());
        ParsedColumn col = parseColumnDef(rest);
        if (col != null) {
          ParsedTable existing = allDefs.get(fullKey);
          if (existing != null && existing.columns.stream().noneMatch(c -> c.name.equals(col.name))) existing.columns.add(col);
        }
      }
    }

    Map<String, ParsedTable> result = new LinkedHashMap<>();
    for (Map.Entry<String, ParsedTable> e : allDefs.entrySet()) {
      String[] parts = e.getKey().split("\\.", 2);
      if (parts[0].equals(targetDb)) result.put(parts[1], e.getValue());
    }
    for (Map.Entry<String, String> e : clones.entrySet()) {
      String[] parts = e.getKey().split("\\.", 2);
      if (!parts[0].equals(targetDb)) continue;
      ParsedTable source = allDefs.get(e.getValue());
      if (source != null) {
        result.put(parts[1], new ParsedTable(new ArrayList<>(source.columns), source.engineFull, source.partitionKey, source.sortingKey, source.ttl));
      }
    }
    for (String stmt : statements) {
      Matcher alterMatch = Pattern.compile("ALTER\\s+TABLE\\s+(\\w+)\\.(\\w+)\\s+ADD\\s+COLUMN\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?", Pattern.CASE_INSENSITIVE).matcher(stmt);
      if (!alterMatch.find()) continue;
      if (!alterMatch.group(1).equals(targetDb)) continue;
      ParsedTable existing = result.get(alterMatch.group(2));
      if (existing == null) continue;
      String rest = stmt.substring(alterMatch.end());
      ParsedColumn col = parseColumnDef(rest);
      if (col != null && existing.columns.stream().noneMatch(c -> c.name.equals(col.name))) existing.columns.add(col);
    }
    return result;
  }

  private static String stripLineComments(String sql) {
    StringBuilder result = new StringBuilder();
    boolean inQuote = false;
    int i = 0;
    while (i < sql.length()) {
      char ch = sql.charAt(i);
      char next = i + 1 < sql.length() ? sql.charAt(i + 1) : '\0';
      if (inQuote) {
        result.append(ch);
        if (ch == '\'' && next == '\'') { result.append('\''); i += 2; continue; }
        if (ch == '\'') inQuote = false;
        i++;
        continue;
      }
      if (ch == '\'') { inQuote = true; result.append(ch); i++; continue; }
      if (ch == '-' && next == '-') {
        int nl = sql.indexOf('\n', i);
        i = nl == -1 ? sql.length() : nl;
        continue;
      }
      result.append(ch);
      i++;
    }
    return result.toString();
  }

  private static List<ParsedColumn> parseCreateTableColumns(String sql) {
    int bodyStart = sql.indexOf('(');
    if (bodyStart == -1) return new ArrayList<>();
    int depth = 1;
    int i = bodyStart + 1;
    while (i < sql.length() && depth > 0) {
      char ch = sql.charAt(i);
      if (ch == '\'') { i++; while (i < sql.length() && sql.charAt(i) != '\'') i++; i++; continue; }
      if (ch == '(') depth++;
      if (ch == ')') depth--;
      i++;
    }
    String rawBody = sql.substring(bodyStart + 1, i - 1);
    String body = stripLineComments(rawBody);

    List<String> parts = new ArrayList<>();
    StringBuilder current = new StringBuilder();
    depth = 0;
    for (char ch : body.toCharArray()) {
      if (ch == '(') depth++;
      if (ch == ')') depth--;
      if (ch == ',' && depth == 0) { parts.add(current.toString().trim()); current.setLength(0); }
      else current.append(ch);
    }
    if (!current.toString().trim().isEmpty()) parts.add(current.toString().trim());

    List<ParsedColumn> cols = new ArrayList<>();
    for (String p : parts) {
      ParsedColumn c = parseColumnDef(p);
      if (c != null) cols.add(c);
    }
    return cols;
  }

  private static ParsedColumn parseColumnDef(String line) {
    String trimmed = line.trim();
    if (trimmed.isEmpty()) return null;

    Matcher nameMatch = Pattern.compile("^`?(\\w+)`?\\s+").matcher(trimmed);
    if (!nameMatch.find()) return null;
    String name = nameMatch.group(1);
    int pos = nameMatch.end();

    StringBuilder type = new StringBuilder();
    int depth = 0;
    while (pos < trimmed.length()) {
      char ch = trimmed.charAt(pos);
      if (ch == '(') depth++;
      if (ch == ')') depth--;
      if (ch == ' ' && depth == 0) break;
      type.append(ch);
      pos++;
    }
    if (type.length() == 0) return null;

    String defaultKind = "";
    String defaultExpression = "";
    String rest = trimmed.substring(pos).trim();
    Matcher defMatch = Pattern.compile("^(DEFAULT|MATERIALIZED|ALIAS)\\s+", Pattern.CASE_INSENSITIVE).matcher(rest);
    if (defMatch.find()) {
      defaultKind = defMatch.group(1).toUpperCase();
      String expr = rest.substring(defMatch.end());
      expr = expr.replaceAll("(?i)\\s+AFTER\\s+\\S+\\s*$", "");
      expr = expr.replaceAll("(?i)\\s+COMMENT\\s+'(?:[^'\\\\]|\\\\.)*'\\s*$", "");
      defaultExpression = expr.trim();
    }
    return new ParsedColumn(name, type.toString(), defaultKind, defaultExpression);
  }

  private static String extractEngineFullFromDdl(String sql) {
    Matcher m = Pattern.compile("\\)\\s*ENGINE\\s*=\\s*(\\w+(?:\\([^)]*\\))?)", Pattern.CASE_INSENSITIVE).matcher(sql);
    return m.find() ? m.group(1) : "";
  }

  private static String extractClauseBetween(String sql, String startKeyword, List<String> stopKeywords) {
    Matcher engineM = Pattern.compile("\\)\\s*ENGINE\\b", Pattern.CASE_INSENSITIVE).matcher(sql);
    if (!engineM.find()) return "";
    String afterEngine = sql.substring(engineM.start());

    Matcher startMatch = Pattern.compile("\\b" + startKeyword + "\\s+", Pattern.CASE_INSENSITIVE).matcher(afterEngine);
    if (!startMatch.find()) return "";
    int start = startMatch.end();
    int end = afterEngine.length();

    for (String stop : stopKeywords) {
      Matcher stopMatch = Pattern.compile("\\b" + stop.replace(" ", "\\s+") + "\\b", Pattern.CASE_INSENSITIVE).matcher(afterEngine.substring(start));
      if (stopMatch.find() && start + stopMatch.start() < end) end = start + stopMatch.start();
    }
    return afterEngine.substring(start, end).trim();
  }

  private static String normalizeKey(String key) {
    String s = key.trim();
    if (s.startsWith("(") && s.endsWith(")")) s = s.substring(1, s.length() - 1);
    return s.replaceAll("\\s+", " ").trim();
  }

  private static final Map<Integer, Integer> DECIMAL_PRECISION = Map.of(32, 9, 64, 18, 128, 38, 256, 76);

  private static String normalizeType(String type) {
    Matcher m = Pattern.compile("^Decimal(\\d+)\\((\\d+)\\)$").matcher(type);
    if (m.find()) {
      Integer precision = DECIMAL_PRECISION.get(Integer.parseInt(m.group(1)));
      if (precision != null) return "Decimal(" + precision + ", " + m.group(2) + ")";
    }
    Matcher nm = Pattern.compile("^(Nullable|LowCardinality|Array)\\((.+)\\)$").matcher(type);
    if (nm.find()) return nm.group(1) + "(" + normalizeType(nm.group(2)) + ")";
    return type;
  }

  private static String normalizeDefault(String def) {
    return def.replaceAll("\\s+", " ").trim().toLowerCase();
  }

  private static String extractEnginePart(String engineFull) {
    Matcher m = Pattern.compile("^(\\w+(?:\\([^)]*\\))?)").matcher(engineFull);
    return m.find() ? m.group(1) : engineFull;
  }

  private static String normalizeEngine(String engine) {
    return engine.replaceAll("\\s+", "").replaceAll("\\(\\)$", "");
  }

  private static String normalizeTtl(String ttl) {
    String s = ttl.replaceAll("\\s+", " ").trim().toLowerCase();
    s = Pattern.compile("interval\\s+(\\d+)\\s+(second|minute|hour|day|week|month|quarter|year)")
        .matcher(s).replaceAll(mr -> "tointerval" + mr.group(2) + "(" + mr.group(1) + ")");
    s = s.replaceAll("\\s+delete\\s*$", "");
    return s;
  }

  private static String extractTtlFromCreateQuery(String sql) {
    Matcher m = Pattern.compile("\\bTTL\\s+(.+?)(?:\\s+SETTINGS\\b|\\s*$)", Pattern.CASE_INSENSITIVE | Pattern.DOTALL).matcher(sql);
    return m.find() ? m.group(1).trim() : "";
  }

  private static String extractMvToTable(String sql) {
    Matcher m = Pattern.compile("\\bTO\\s+(?:\\w+\\.)?(\\w+)", Pattern.CASE_INSENSITIVE).matcher(sql);
    return m.find() ? m.group(1) : "";
  }

  private static String extractMvSelect(String sql) {
    Matcher m = Pattern.compile("\\bAS\\s+(SELECT\\b.+)", Pattern.CASE_INSENSITIVE | Pattern.DOTALL).matcher(sql);
    return m.find() ? m.group(1) : "";
  }

  private static String normalizeMvSelect(String select) {
    return select.replaceAll("`", "")
        .replaceAll("\\b\\w+\\.", "")
        .replaceAll("\\s+", " ")
        .replaceAll("\\s*,\\s*", ", ")
        .replaceAll("\\(\\s+", "(")
        .replaceAll("\\s+\\)", ")")
        .trim()
        .toLowerCase();
  }

  private List<ParsedMaterializedView> parseDdlMaterializedViews(String content, String targetDb) {
    List<String> statements = splitSqlStatements(content);
    List<ParsedMaterializedView> result = new ArrayList<>();
    for (String stmt : statements) {
      Matcher m = Pattern.compile("CREATE\\s+MATERIALIZED\\s+VIEW\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?(\\w+)\\.(\\w+)\\s+TO\\s+(?:\\w+\\.)?(\\w+)\\s+AS\\s+(SELECT\\b.+)",
          Pattern.CASE_INSENSITIVE | Pattern.DOTALL).matcher(stmt);
      if (!m.find()) continue;
      if (!m.group(1).equals(targetDb)) continue;
      result.add(new ParsedMaterializedView(m.group(2), m.group(3), m.group(4)));
    }
    return result;
  }
}
