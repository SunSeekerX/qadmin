package com.qadmin.modules.monitor.database

import com.qadmin.common.DataObj
import com.qadmin.common.RequiresRoles
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController

// 数据库浏览（对齐 routes.go /monitor/database/*）：tables/columns/indexes/data/create-sql。
// 数据库行浏览=全库读（含 user 表 MD5+salt、凭据表），锁超管 admin 角色（对齐 NestJS @RequiresRoles('admin')/Go/Rust）。
@RestController
@RequestMapping("/monitor/database")
class DatabaseController(private val databaseService: DatabaseService) {

    @GetMapping("/tables")
    @RequiresRoles(["admin"])
    fun tables(): Any? = DataObj.create(databaseService.listTables())

    @GetMapping("/columns/{tableName}")
    @RequiresRoles(["admin"])
    fun columns(@PathVariable tableName: String): Any? = DataObj.create(databaseService.getColumns(tableName))

    @GetMapping("/indexes/{tableName}")
    @RequiresRoles(["admin"])
    fun indexes(@PathVariable tableName: String): Any? = DataObj.create(databaseService.getIndexes(tableName))

    @GetMapping("/data/{tableName}")
    @RequiresRoles(["admin"])
    fun data(
        @PathVariable tableName: String,
        @RequestParam(defaultValue = "1") pageNum: Int,
        @RequestParam(defaultValue = "100") pageSize: Int,
        @RequestParam(required = false) filterColumn: String?,
        @RequestParam(required = false) filterValue: String?,
        @RequestParam(defaultValue = "like") filterMode: String?,
        @RequestParam(required = false) orderByColumn: String?,
        @RequestParam(required = false) isAsc: String?,
    ): Any? = DataObj.create(
        databaseService.getTableData(tableName, pageNum, pageSize, filterColumn, filterValue, filterMode, orderByColumn, isAsc),
    )

    @GetMapping("/create-sql/{tableName}")
    @RequiresRoles(["admin"])
    fun createSql(@PathVariable tableName: String): Any? = DataObj.create(databaseService.getCreateSql(tableName))
}
