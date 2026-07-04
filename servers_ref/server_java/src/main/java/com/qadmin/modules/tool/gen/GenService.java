package com.qadmin.modules.tool.gen;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.modules.tool.gen.dto.GenDto;
import com.qadmin.modules.tool.gen.entity.GenTable;
import com.qadmin.modules.tool.gen.entity.GenTableColumn;
import com.qadmin.modules.tool.gen.mapper.GenTableColumnMapper;
import com.qadmin.modules.tool.gen.mapper.GenTableMapper;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.jdbc.core.JdbcTemplate;
import org.springframework.stereotype.Service;

// 代码生成服务（对齐 NestJS gen.service.ts）：导入表/编辑/预览/生成到磁盘/打包下载/同步结构
// DB 结构通过 information_schema 读取（JdbcTemplate），表名先白名单校验防注入
@Service
public class GenService {

  private static final Logger log = LoggerFactory.getLogger(GenService.class);
  // 表名合法性：仅字母数字下划线（防注入）
  private static final Pattern NAME_REGEX = Pattern.compile("^[a-zA-Z0-9_]+$");

  private final GenTableMapper tableMapper;
  private final GenTableColumnMapper columnMapper;
  private final JdbcTemplate jdbc;

  public GenService(GenTableMapper tableMapper, GenTableColumnMapper columnMapper, JdbcTemplate jdbc) {
    this.tableMapper = tableMapper;
    this.columnMapper = columnMapper;
    this.jdbc = jdbc;
  }

  // 已导入的生成表分页（对齐 list）
  public PageTable list(GenDto.ReqGenTableList query) {
    QueryWrapper<GenTable> qw = new QueryWrapper<>();
    if (query.getTableName() != null && !query.getTableName().isEmpty()) qw.like("table_name", query.getTableName());
    if (query.getTableComment() != null && !query.getTableComment().isEmpty()) qw.like("table_comment", query.getTableComment());
    qw.orderByDesc("table_id");
    Page<GenTable> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<GenTable> result = tableMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 数据库中尚未导入的表（读 information_schema，手动分页，对齐 listDbTables）
  public PageTable listDbTables(GenDto.ReqDbTableList query) {
    StringBuilder sql = new StringBuilder(
        "SELECT table_name AS tableName, table_comment AS tableComment, create_time AS createTime "
            + "FROM information_schema.tables "
            + "WHERE table_schema = DATABASE() AND table_name NOT IN ('gen_table', 'gen_table_column') "
            + "AND table_name NOT IN (SELECT table_name FROM gen_table)");
    List<Object> params = new ArrayList<>();
    if (query.getTableName() != null && !query.getTableName().isEmpty()) {
      sql.append(" AND table_name LIKE ?");
      params.add("%" + query.getTableName() + "%");
    }
    if (query.getTableComment() != null && !query.getTableComment().isEmpty()) {
      sql.append(" AND table_comment LIKE ?");
      params.add("%" + query.getTableComment() + "%");
    }
    sql.append(" ORDER BY create_time DESC");
    List<Map<String, Object>> all = jdbc.queryForList(sql.toString(), params.toArray());
    int pageNum = (int) query.getPageNum().longValue();
    int pageSize = (int) query.getPageSize().longValue();
    int skip = Math.max(0, (pageNum - 1) * pageSize);
    int end = Math.min(all.size(), skip + pageSize);
    List<Map<String, Object>> rows = skip >= all.size() ? new ArrayList<>() : all.subList(skip, end);
    return new PageTable(rows, all.size());
  }

  // 表 + 字段详情（对齐 getInfo，挂载 columns）
  public GenTable getInfo(Long tableId) {
    GenTable table = tableMapper.selectById(tableId);
    if (table == null) throw new ApiException("生成配置不存在");
    table.setColumns(findColumns(table.getTableId()));
    return table;
  }

  // 导入表（从 DB 读结构，建 gen_table + gen_table_column，对齐 importTables）
  public void importTables(List<String> tableNames, String userName) {
    for (String tableName : tableNames) {
      if (!NAME_REGEX.matcher(tableName).matches()) throw new ApiException("非法表名：" + tableName);
      GenTable exist = tableMapper.selectOne(new QueryWrapper<GenTable>().eq("table_name", tableName));
      if (exist != null) continue;
      List<Map<String, Object>> metaRows = jdbc.queryForList(
          "SELECT table_comment AS tableComment FROM information_schema.tables WHERE table_schema = DATABASE() AND table_name = ?",
          tableName);
      if (metaRows.isEmpty()) throw new ApiException("表不存在：" + tableName);
      String tableComment = strVal(metaRows.get(0).get("tableComment"));
      String businessName = GenUtils.toCamelCase(GenUtils.stripTablePrefix(tableName));
      GenTable table = new GenTable();
      table.setTableName(tableName);
      table.setTableComment(tableComment);
      table.setClassName(GenUtils.toPascalCase(GenUtils.stripTablePrefix(tableName)));
      table.setBusinessName(businessName);
      table.setModuleName("system");
      table.setFunctionName(tableComment.isEmpty() ? businessName : tableComment);
      table.setFunctionAuthor("");
      table.setTplCategory("crud");
      table.setPackageName("");
      table.setGenType("0");
      table.setGenPath("/");
      table.setTreeCode("");
      table.setTreeParentCode("");
      table.setTreeName("");
      table.setSubTableName("");
      table.setSubTableFkName("");
      table.setCreateBy(userName);
      table.setUpdateBy(userName);
      tableMapper.insert(table);
      List<Map<String, Object>> dbCols = readDbColumns(tableName);
      List<GenTableColumn> columnEntities = new ArrayList<>();
      int sort = 1;
      for (Map<String, Object> col : dbCols) {
        columnEntities.add(buildColumn(table.getTableId(), col, sort++, userName));
      }
      for (GenTableColumn col : columnEntities) columnMapper.insert(col);
    }
  }

  // 修改生成配置（表字段 + 各列配置，对齐 update）
  public void update(GenDto.ReqUpdateGenTable dto, String userName) {
    GenTable exist = tableMapper.selectById(dto.getTableId());
    if (exist == null) throw new ApiException("生成配置不存在");
    GenTable table = new GenTable();
    table.setTableId(dto.getTableId());
    table.setTableComment(dto.getTableComment());
    table.setClassName(dto.getClassName());
    table.setFunctionName(dto.getFunctionName());
    table.setFunctionAuthor(dto.getFunctionAuthor());
    table.setRemark(dto.getRemark());
    table.setGenType(dto.getGenType());
    table.setGenPath(dto.getGenPath());
    table.setModuleName(dto.getModuleName());
    table.setBusinessName(dto.getBusinessName());
    table.setPackageName(dto.getPackageName());
    table.setParentMenuId(dto.getParentMenuId());
    table.setTplCategory(dto.getTplCategory());
    table.setTreeCode(dto.getTreeCode());
    table.setTreeName(dto.getTreeName());
    table.setTreeParentCode(dto.getTreeParentCode());
    table.setSubTableName(dto.getSubTableName());
    table.setSubTableFkName(dto.getSubTableFkName());
    table.setUpdateBy(userName);
    table.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
    tableMapper.updateById(table);
    if (dto.getColumns() == null) return;
    for (GenTableColumn col : dto.getColumns()) {
      if (col.getColumnId() == null) continue;
      GenTableColumn upd = new GenTableColumn();
      upd.setColumnId(col.getColumnId());
      upd.setColumnComment(col.getColumnComment());
      upd.setJavaType(col.getJavaType());
      upd.setJavaField(col.getJavaField());
      upd.setIsInsert(col.getIsInsert());
      upd.setIsEdit(col.getIsEdit());
      upd.setIsList(col.getIsList());
      upd.setIsQuery(col.getIsQuery());
      upd.setIsRequired(col.getIsRequired());
      upd.setQueryType(col.getQueryType());
      upd.setHtmlType(col.getHtmlType());
      upd.setDictType(col.getDictType());
      upd.setSort(col.getSort());
      upd.setUpdateBy(userName);
      upd.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
      columnMapper.updateById(upd);
    }
  }

  // 删除生成配置（表 + 字段，对齐 delete；批量 IN，不逐条循环）
  public void delete(List<Long> tableIds) {
    if (tableIds == null || tableIds.isEmpty()) return;
    tableMapper.deleteByIds(tableIds);
    columnMapper.delete(new QueryWrapper<GenTableColumn>().in("table_id", tableIds));
  }

  // 预览：返回 {相对路径: 源码}（对齐 preview）
  public Map<String, String> preview(Long tableId) {
    GenTable table = getInfo(tableId);
    return GenTemplates.renderAll(table, table.getColumns());
  }

  // 生成到磁盘：gen_type=1 写 genPath，否则写 cwd/codegen-output/<业务名>（对齐 genCode）
  public Map<String, String> genCode(String tableName) {
    GenTable table = findByTableName(tableName);
    if (table == null) throw new ApiException("未导入该表，请先导入");
    List<GenTableColumn> columns = findColumns(table.getTableId());
    Map<String, String> files = GenTemplates.renderAll(table, columns);
    Path outDir = resolveOutDir(table);
    try {
      for (Map.Entry<String, String> entry : files.entrySet()) {
        Path full = outDir.resolve(entry.getKey());
        Files.createDirectories(full.getParent());
        Files.writeString(full, entry.getValue(), StandardCharsets.UTF_8);
      }
    } catch (IOException e) {
      log.error("gen code to disk failed", e);
      throw new ApiException("生成失败：" + e.getMessage());
    }
    Map<String, String> result = new LinkedHashMap<>();
    result.put("path", outDir.toString());
    return result;
  }

  // 生成输出目录限定在沙箱根(cwd/codegen-output)内：genType=1 的 genPath 作为沙箱内子路径解析，
  // 禁止用绝对路径 / .. 逃逸沙箱（防"代码生成权限"放大成服务端任意路径写文件，对齐 NestJS resolveOutDir）
  private Path resolveOutDir(GenTable table) {
    Path sandboxRoot = Paths.get(System.getProperty("user.dir"), "codegen-output").toAbsolutePath().normalize();
    String sub;
    if ("1".equals(table.getGenType()) && table.getGenPath() != null && !table.getGenPath().isEmpty() && !"/".equals(table.getGenPath())) {
      // 剥离开头斜杠，作为沙箱内相对子路径
      sub = table.getGenPath().replaceFirst("^[/\\\\]+", "");
    } else {
      sub = table.getBusinessName() == null || table.getBusinessName().isEmpty() ? "gen" : table.getBusinessName();
    }
    Path outDir = sandboxRoot.resolve(sub).normalize();
    if (!outDir.equals(sandboxRoot) && !outDir.startsWith(sandboxRoot + java.io.File.separator)) {
      throw new ApiException("生成路径越界，必须位于 codegen-output 沙箱目录内");
    }
    return outDir;
  }

  // 多表打包为 zip 字节流（对齐前端 batchGenCode + $download.zip）
  public byte[] batchGenZip(List<String> tableNames) {
    if (tableNames == null || tableNames.isEmpty()) throw new ApiException("请选择要生成的表");
    ByteArrayOutputStream baos = new ByteArrayOutputStream();
    try (ZipOutputStream zip = new ZipOutputStream(baos)) {
      for (String tableName : tableNames) {
        GenTable table = findByTableName(tableName);
        if (table == null) throw new ApiException("未导入该表：" + tableName);
        List<GenTableColumn> columns = findColumns(table.getTableId());
        Map<String, String> files = GenTemplates.renderAll(table, columns);
        for (Map.Entry<String, String> entry : files.entrySet()) {
          zip.putNextEntry(new ZipEntry(entry.getKey()));
          zip.write(entry.getValue().getBytes(StandardCharsets.UTF_8));
          zip.closeEntry();
        }
      }
    } catch (IOException e) {
      log.error("gen code zip failed", e);
      throw new ApiException("打包失败：" + e.getMessage());
    }
    return baos.toByteArray();
  }

  // 同步数据库：新增列补入，删除列移除，已有列配置保留（对齐 synchDb）
  public void synchDb(String tableName, String userName) {
    GenTable table = findByTableName(tableName);
    if (table == null) throw new ApiException("未导入该表");
    List<Map<String, Object>> dbCols = readDbColumns(tableName);
    List<GenTableColumn> existing = findColumns(table.getTableId());
    Set<String> existingNames = new HashSet<>();
    for (GenTableColumn c : existing) existingNames.add(c.getColumnName());
    Set<String> dbNames = new HashSet<>();
    for (Map<String, Object> c : dbCols) dbNames.add(strVal(c.get("columnName")));
    // 新增列
    int sort = existing.size() + 1;
    List<GenTableColumn> toAdd = new ArrayList<>();
    for (Map<String, Object> col : dbCols) {
      if (!existingNames.contains(strVal(col.get("columnName")))) toAdd.add(buildColumn(table.getTableId(), col, sort++, userName));
    }
    for (GenTableColumn col : toAdd) columnMapper.insert(col);
    // 删除列（批量 IN）
    List<Long> removeIds = new ArrayList<>();
    for (GenTableColumn c : existing) {
      if (!dbNames.contains(c.getColumnName())) removeIds.add(c.getColumnId());
    }
    if (!removeIds.isEmpty()) columnMapper.deleteByIds(removeIds);
  }

  // 读取某表的列结构（information_schema）
  private List<Map<String, Object>> readDbColumns(String tableName) {
    return jdbc.queryForList(
        "SELECT column_name AS columnName, column_comment AS columnComment, column_type AS columnType, "
            + "is_nullable AS isNullable, column_key AS columnKey, extra AS extra "
            + "FROM information_schema.columns WHERE table_schema = DATABASE() AND table_name = ? ORDER BY ordinal_position",
        tableName);
  }

  // DB 列 → GenTableColumn（含默认勾选/类型推断，对齐 buildColumn）
  private GenTableColumn buildColumn(Long tableId, Map<String, Object> dbCol, int sort, String userName) {
    String columnName = strVal(dbCol.get("columnName"));
    String columnType = strVal(dbCol.get("columnType"));
    String javaType = GenUtils.mysqlToJavaType(columnType);
    boolean isPk = "PRI".equals(strVal(dbCol.get("columnKey")));
    boolean isBase = GenUtils.BASE_COLUMNS.contains(columnName);
    boolean notNull = "NO".equals(strVal(dbCol.get("isNullable")));
    GenTableColumn column = new GenTableColumn();
    column.setTableId(tableId);
    column.setColumnName(columnName);
    column.setColumnComment(strVal(dbCol.get("columnComment")));
    column.setColumnType(columnType);
    column.setJavaType(javaType);
    column.setJavaField(GenUtils.toCamelCase(columnName));
    column.setIsPk(isPk ? "1" : "0");
    column.setIsIncrement(strVal(dbCol.get("extra")).contains("auto_increment") ? "1" : "0");
    column.setIsRequired(notNull && !isPk && !isBase ? "1" : "0");
    column.setIsInsert(isPk ? "0" : "1");
    column.setIsEdit(isPk || isBase ? "0" : "1");
    column.setIsList(isBase ? "0" : "1");
    column.setIsQuery("0");
    column.setQueryType("EQ");
    column.setHtmlType(GenUtils.inferHtmlType(columnName, javaType, GenUtils.isTextType(columnType)));
    column.setDictType("");
    column.setSort(sort);
    column.setCreateBy(userName);
    column.setUpdateBy(userName);
    return column;
  }

  // 字段列表（按 sort 升序）
  private List<GenTableColumn> findColumns(Long tableId) {
    return columnMapper.selectList(new QueryWrapper<GenTableColumn>().eq("table_id", tableId).orderByAsc("sort"));
  }

  // 通过表名查生成配置
  private GenTable findByTableName(String tableName) {
    return tableMapper.selectOne(new QueryWrapper<GenTable>().eq("table_name", tableName));
  }

  // null 安全转字符串
  private String strVal(Object v) {
    return v == null ? "" : String.valueOf(v);
  }
}
