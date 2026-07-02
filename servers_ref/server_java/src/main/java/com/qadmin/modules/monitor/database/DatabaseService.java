package com.qadmin.modules.monitor.database;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.regex.Pattern;

import com.qadmin.common.ApiException;
import org.springframework.jdbc.core.JdbcTemplate;
import org.springframework.stereotype.Service;

// 数据库浏览服务（tables/columns/indexes/data/create-sql）
// 字段严格对齐 server_go database_service.go；表名/列名先白名单校验防注入
@Service
public class DatabaseService {

  // 表名/列名合法性：仅字母数字下划线
  private static final Pattern NAME_REGEX = Pattern.compile("^[a-zA-Z0-9_]+$");

  private final JdbcTemplate jdbc;

  public DatabaseService(JdbcTemplate jdbc) {
    this.jdbc = jdbc;
  }

  // 校验表名存在（防注入）
  private String validateTableName(String tableName) {
    if (tableName == null || !NAME_REGEX.matcher(tableName).matches()) throw new ApiException("非法表名");
    List<Map<String, Object>> rows = jdbc.queryForList(
        "SELECT TABLE_NAME FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ?",
        tableName);
    if (rows.isEmpty()) throw new ApiException("表不存在");
    return String.valueOf(rows.get(0).get("TABLE_NAME"));
  }

  // 校验列名存在于表（防注入）
  private String validateColumnName(String tableName, String columnName) {
    if (columnName == null || !NAME_REGEX.matcher(columnName).matches()) throw new ApiException("非法列名");
    List<Map<String, Object>> rows = jdbc.queryForList(
        "SELECT COLUMN_NAME FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? AND COLUMN_NAME = ?",
        tableName, columnName);
    if (rows.isEmpty()) throw new ApiException("列不存在");
    return String.valueOf(rows.get(0).get("COLUMN_NAME"));
  }

  // GET /monitor/database/tables：库内所有表元信息
  public List<Map<String, Object>> listTables() {
    return jdbc.queryForList(
        "SELECT TABLE_NAME AS tableName, AUTO_INCREMENT AS autoIncrement, UPDATE_TIME AS updateTime, "
            + "DATA_LENGTH AS dataLength, INDEX_LENGTH AS indexLength, ENGINE AS engine, "
            + "TABLE_ROWS AS tableRows, TABLE_COMMENT AS tableComment, CREATE_TIME AS createTime "
            + "FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() ORDER BY TABLE_NAME");
  }

  // GET /monitor/database/columns/:tableName：列定义
  public List<Map<String, Object>> getColumns(String tableName) {
    String safe = validateTableName(tableName);
    return jdbc.queryForList(
        "SELECT COLUMN_NAME AS columnName, COLUMN_TYPE AS columnType, IS_NULLABLE AS isNullable, "
            + "COLUMN_DEFAULT AS columnDefault, COLUMN_COMMENT AS columnComment, COLUMN_KEY AS columnKey, "
            + "EXTRA AS extra, ORDINAL_POSITION AS ordinalPosition "
            + "FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? "
            + "ORDER BY ORDINAL_POSITION",
        safe);
  }

  // GET /monitor/database/indexes/:tableName：SHOW INDEX，Cardinality 统一转 string（对齐 Go）
  public List<Map<String, Object>> getIndexes(String tableName) {
    String safe = validateTableName(tableName);
    List<Map<String, Object>> indexes = jdbc.queryForList("SHOW INDEX FROM `" + safe + "`");
    for (Map<String, Object> idx : indexes) {
      Object card = idx.get("Cardinality");
      if (card instanceof Number n) idx.put("Cardinality", String.valueOf(n.longValue()));
    }
    return indexes;
  }

  // GET /monitor/database/data/:tableName：分页 + 过滤 + 排序，返回 {rows,total,columns}
  public Map<String, Object> getTableData(String tableName, int pageNum, int pageSize,
                                          String filterColumn, String filterValue, String filterMode,
                                          String orderByColumn, String isAsc) {
    String safe = validateTableName(tableName);
    if (pageNum < 1) pageNum = 1;
    if (pageSize < 1 || pageSize > 1000) pageSize = 100;

    // WHERE
    String whereClause = "";
    List<Object> whereArgs = new ArrayList<>();
    if (filterColumn != null && !filterColumn.isEmpty() && filterValue != null && !filterValue.isEmpty()) {
      String safeCol = validateColumnName(safe, filterColumn);
      if ("exact".equals(filterMode)) {
        whereClause = "WHERE `" + safeCol + "` = ?";
        whereArgs.add(filterValue);
      } else {
        whereClause = "WHERE `" + safeCol + "` LIKE ?";
        whereArgs.add("%" + filterValue + "%");
      }
    }

    // COUNT
    Long total = jdbc.queryForObject("SELECT COUNT(*) FROM `" + safe + "` " + whereClause, Long.class,
        whereArgs.toArray());
    long totalVal = total == null ? 0 : total;

    // ORDER BY（自定义列或主键，追加主键保证稳定）
    List<String> pkCols = getPrimaryKeyColumns(safe);
    String orderClause = "";
    if (orderByColumn != null && !orderByColumn.isEmpty()) {
      String safeOrderCol = validateColumnName(safe, orderByColumn);
      String direction = "ascending".equals(isAsc) ? "ASC" : "DESC";
      StringBuilder sb = new StringBuilder("ORDER BY `" + safeOrderCol + "` " + direction);
      for (String pk : pkCols) {
        if (!pk.equals(safeOrderCol)) sb.append(", `").append(pk).append("` ").append(direction);
      }
      orderClause = sb.toString();
    } else if (!pkCols.isEmpty()) {
      List<String> parts = new ArrayList<>();
      for (String pk : pkCols) parts.add("`" + pk + "` ASC");
      orderClause = "ORDER BY " + String.join(", ", parts);
    }

    // 数据
    int offset = (pageNum - 1) * pageSize;
    List<Object> queryArgs = new ArrayList<>(whereArgs);
    queryArgs.add(pageSize);
    queryArgs.add(offset);
    List<Map<String, Object>> rows = jdbc.queryForList(
        "SELECT * FROM `" + safe + "` " + whereClause + " " + orderClause + " LIMIT ? OFFSET ?",
        queryArgs.toArray());

    // 列名
    List<String> columns = new ArrayList<>();
    if (!rows.isEmpty()) {
      columns.addAll(rows.get(0).keySet());
    } else {
      List<Map<String, Object>> colRows = jdbc.queryForList(
          "SELECT COLUMN_NAME AS columnName FROM information_schema.COLUMNS "
              + "WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? ORDER BY ORDINAL_POSITION",
          safe);
      for (Map<String, Object> col : colRows) columns.add(String.valueOf(col.get("columnName")));
    }

    Map<String, Object> result = new LinkedHashMap<>();
    result.put("rows", rows);
    result.put("total", totalVal);
    result.put("columns", columns);
    return result;
  }

  // GET /monitor/database/create-sql/:tableName：SHOW CREATE TABLE
  public Map<String, Object> getCreateSql(String tableName) {
    String safe = validateTableName(tableName);
    Map<String, Object> row = jdbc.queryForMap("SHOW CREATE TABLE `" + safe + "`");
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("tableName", safe);
    result.put("createSql", row.get("Create Table"));
    return result;
  }

  // 主键列（按位置序）
  private List<String> getPrimaryKeyColumns(String tableName) {
    List<Map<String, Object>> rows = jdbc.queryForList(
        "SELECT COLUMN_NAME AS columnName FROM information_schema.KEY_COLUMN_USAGE "
            + "WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? AND CONSTRAINT_NAME = 'PRIMARY' "
            + "ORDER BY ORDINAL_POSITION",
        tableName);
    List<String> result = new ArrayList<>();
    for (Map<String, Object> row : rows) result.add(String.valueOf(row.get("columnName")));
    return result;
  }
}
