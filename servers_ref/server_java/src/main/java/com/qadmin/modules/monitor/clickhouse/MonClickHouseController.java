package com.qadmin.modules.monitor.clickhouse;

import java.util.List;
import java.util.Map;

import com.qadmin.common.DataObj;
import com.qadmin.common.anno.RequiresPermissions;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;

// ClickHouse 管理控制器（对齐 NestJS mon_clickhouse.controller.ts，8 端点）
// 权限：查看 monitor:clickhouse:list；执行 DDL monitor:clickhouse:ddl（seed 见 sys_menu 105-107）
// 响应经 GlobalResponseAdvice 扁平包装；CH 不可用时 service 抛 ClickHouseUnavailableException → HTTP 503
@RestController
@RequestMapping("monitor/clickhouse")
public class MonClickHouseController {

  private final MonClickHouseService clickhouseService;

  public MonClickHouseController(MonClickHouseService clickhouseService) {
    this.clickhouseService = clickhouseService;
  }

  // 库内表列表（含 parts 统计）
  @GetMapping("/tables")
  @RequiresPermissions("monitor:clickhouse:list")
  public DataObj<List<Map<String, Object>>> getTables() {
    return DataObj.create(clickhouseService.getTables());
  }

  // 列信息
  @GetMapping("/columns/{tableName}")
  @RequiresPermissions("monitor:clickhouse:list")
  public DataObj<List<Map<String, Object>>> getColumns(@PathVariable String tableName) {
    return DataObj.create(clickhouseService.getColumns(tableName));
  }

  // 表数据分页浏览（filterColumn/filterValue/filterMode + orderByColumn/isAsc）
  @GetMapping("/data/{tableName}")
  @RequiresPermissions("monitor:clickhouse:list")
  public DataObj<Map<String, Object>> getTableData(@PathVariable String tableName,
                                                   @RequestParam(defaultValue = "1") int pageNum,
                                                   @RequestParam(defaultValue = "500") int pageSize,
                                                   @RequestParam(required = false) String filterColumn,
                                                   @RequestParam(required = false) String filterValue,
                                                   @RequestParam(required = false) String filterMode,
                                                   @RequestParam(required = false) String orderByColumn,
                                                   @RequestParam(required = false) String isAsc) {
    return DataObj.create(clickhouseService.getTableData(
        tableName, pageNum, pageSize, filterColumn, filterValue, filterMode, orderByColumn, isAsc));
  }

  // SHOW CREATE TABLE
  @GetMapping("/create-sql/{tableName}")
  @RequiresPermissions("monitor:clickhouse:list")
  public DataObj<Map<String, Object>> getCreateSql(@PathVariable String tableName) {
    return DataObj.create(clickhouseService.getCreateSql(tableName));
  }

  // 读 clickhouse_ddl.sql 文件内容（__DB__ 已替换为当前库名）
  @GetMapping("/ddl-content")
  @RequiresPermissions("monitor:clickhouse:list")
  public DataObj<Map<String, Object>> getDdlContent() {
    return DataObj.create(clickhouseService.getDdlContent());
  }

  // 当前 CH schema 快照
  @GetMapping("/schema-snapshot")
  @RequiresPermissions("monitor:clickhouse:list")
  public DataObj<Map<String, Object>> getSchemaSnapshot() {
    return DataObj.create(clickhouseService.getSchemaSnapshot());
  }

  // DDL 文件 vs 实际 schema 差异
  @GetMapping("/schema-diff")
  @RequiresPermissions("monitor:clickhouse:list")
  public DataObj<Map<String, Object>> getSchemaDiff() {
    return DataObj.create(clickhouseService.getSchemaDiff());
  }

  // 执行 DDL 文件建表（自动补列），需 monitor:clickhouse:ddl
  @PostMapping("/execute-ddl")
  @RequiresPermissions("monitor:clickhouse:ddl")
  public DataObj<Map<String, Object>> executeDdl() {
    return DataObj.create(clickhouseService.executeDdl());
  }
}
