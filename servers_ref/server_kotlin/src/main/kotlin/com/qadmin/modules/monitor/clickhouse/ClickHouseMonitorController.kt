package com.qadmin.modules.monitor.clickhouse

import com.qadmin.common.RequiresPermissions
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController

// ClickHouse 监控管理控制器（对齐 NestJS MonClickHouseController，前缀 /api-kotlin 由 WebConfig 自动加）。
// 读端点权限 monitor:clickhouse:list；execute-ddl 权限 monitor:clickhouse:ddl。
// 返回原始 payload（List/Map），由 ResponseWrapAdvice 平铺包裹（前端 getChXxxApi 读 res.data / 各字段）。
// CH 不可用时 service 抛 ClickHouseUnavailableException → GlobalExceptionHandler 映射 HTTP 503。
@RestController
@RequestMapping("/monitor/clickhouse")
class ClickHouseMonitorController(private val service: ClickHouseMonitorService) {

    @GetMapping("/tables")
    @RequiresPermissions(["monitor:clickhouse:list"])
    fun getTables(): Any? = service.getTables()

    @GetMapping("/columns/{tableName}")
    @RequiresPermissions(["monitor:clickhouse:list"])
    fun getColumns(@PathVariable tableName: String): Any? = service.getColumns(tableName)

    @GetMapping("/data/{tableName}")
    @RequiresPermissions(["monitor:clickhouse:list"])
    fun getTableData(
        @PathVariable tableName: String,
        @RequestParam(defaultValue = "1") pageNum: Int,
        @RequestParam(defaultValue = "500") pageSize: Int,
        @RequestParam(required = false) filterColumn: String?,
        @RequestParam(required = false) filterValue: String?,
        @RequestParam(required = false) filterMode: String?,
        @RequestParam(required = false) orderByColumn: String?,
        @RequestParam(required = false) isAsc: String?,
    ): Any? {
        // 对齐 NestJS PaginationPipe：pageNum/pageSize → skip/take
        val take = if (pageSize > 0) pageSize else 500
        val skip = if (pageNum > 0) (pageNum - 1) * take else 0
        return service.getTableData(tableName, filterColumn, filterValue, filterMode, orderByColumn, isAsc, skip, take)
    }

    @GetMapping("/create-sql/{tableName}")
    @RequiresPermissions(["monitor:clickhouse:list"])
    fun getCreateSql(@PathVariable tableName: String): Any? = service.getCreateSql(tableName)

    @GetMapping("/ddl-content")
    @RequiresPermissions(["monitor:clickhouse:list"])
    fun getDdlContent(): Any? = service.getDdlContent()

    @GetMapping("/schema-snapshot")
    @RequiresPermissions(["monitor:clickhouse:list"])
    fun getSchemaSnapshot(): Any? = service.getSchemaSnapshot()

    @GetMapping("/schema-diff")
    @RequiresPermissions(["monitor:clickhouse:list"])
    fun getSchemaDiff(): Any? = service.getSchemaDiff()

    @PostMapping("/execute-ddl")
    @RequiresPermissions(["monitor:clickhouse:ddl"])
    fun executeDdl(): Any? = service.executeDdl()
}
