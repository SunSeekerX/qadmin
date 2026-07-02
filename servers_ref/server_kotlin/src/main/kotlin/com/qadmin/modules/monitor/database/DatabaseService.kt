package com.qadmin.modules.monitor.database

import com.qadmin.common.ApiException
import org.springframework.jdbc.core.JdbcTemplate
import org.springframework.stereotype.Service

// 数据库浏览服务（对齐 server_go database_service.go）：information_schema 查表/列/索引/建表语句/表数据。
// 表名/列名先校验存在性再拼进 SQL，防注入。
@Service
class DatabaseService(private val jdbc: JdbcTemplate) {

    private val nameRegex = Regex("^[a-zA-Z0-9_]+$")

    // 校验表名存在（防注入），返回库内真实表名
    private fun validateTableName(tableName: String): String {
        if (!nameRegex.matches(tableName)) throw ApiException("非法表名", 500)
        val rows = jdbc.queryForList(
            "SELECT TABLE_NAME FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ?",
            String::class.java, tableName,
        )
        return rows.firstOrNull() ?: throw ApiException("表不存在", 500)
    }

    // 校验列名存在于指定表（防注入）
    private fun validateColumnName(tableName: String, columnName: String): String {
        if (!nameRegex.matches(columnName)) throw ApiException("非法列名", 500)
        val rows = jdbc.queryForList(
            "SELECT COLUMN_NAME FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? AND COLUMN_NAME = ?",
            String::class.java, tableName, columnName,
        )
        return rows.firstOrNull() ?: throw ApiException("列不存在", 500)
    }

    // ListTables —— 全库表信息列表
    fun listTables(): List<Map<String, Any?>> {
        val raw = jdbc.queryForList(
            """
            SELECT
                TABLE_NAME as tableName,
                AUTO_INCREMENT as autoIncrement,
                UPDATE_TIME as updateTime,
                DATA_LENGTH as dataLength,
                INDEX_LENGTH as indexLength,
                ENGINE as engine,
                TABLE_ROWS as tableRows,
                TABLE_COMMENT as tableComment,
                CREATE_TIME as createTime
            FROM information_schema.TABLES
            WHERE TABLE_SCHEMA = DATABASE()
            ORDER BY TABLE_NAME
            """.trimIndent(),
        )
        return raw.map { row ->
            // 对齐 Go：autoIncrement/dataLength/indexLength 转为字符串，tableRows 保持数值
            linkedMapOf(
                "tableName" to row["tableName"],
                "autoIncrement" to (row["autoIncrement"]?.let { (it as Number).toLong().toString() }),
                "updateTime" to row["updateTime"],
                "dataLength" to ((row["dataLength"] as? Number)?.toLong() ?: 0L).toString(),
                "indexLength" to ((row["indexLength"] as? Number)?.toLong() ?: 0L).toString(),
                "engine" to row["engine"],
                "tableRows" to ((row["tableRows"] as? Number)?.toLong() ?: 0L),
                "tableComment" to row["tableComment"],
                "createTime" to row["createTime"],
            )
        }
    }

    // GetColumns —— 表列信息
    fun getColumns(tableName: String): List<Map<String, Any?>> {
        val safe = validateTableName(tableName)
        val raw = jdbc.queryForList(
            """
            SELECT
                COLUMN_NAME as columnName,
                COLUMN_TYPE as columnType,
                IS_NULLABLE as isNullable,
                COLUMN_DEFAULT as columnDefault,
                COLUMN_COMMENT as columnComment,
                COLUMN_KEY as columnKey,
                EXTRA as extra,
                ORDINAL_POSITION as ordinalPosition
            FROM information_schema.COLUMNS
            WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ?
            ORDER BY ORDINAL_POSITION
            """.trimIndent(),
            safe,
        )
        return raw.map { row ->
            linkedMapOf(
                "columnName" to row["columnName"],
                "columnType" to row["columnType"],
                "isNullable" to row["isNullable"],
                "columnDefault" to row["columnDefault"],
                "columnComment" to row["columnComment"],
                "columnKey" to row["columnKey"],
                "extra" to row["extra"],
                "ordinalPosition" to ((row["ordinalPosition"] as? Number)?.toInt() ?: 0),
            )
        }
    }

    // GetIndexes —— SHOW INDEX，Cardinality 对齐 NestJS/Go 返回字符串
    fun getIndexes(tableName: String): List<Map<String, Any?>> {
        val safe = validateTableName(tableName)
        val raw = jdbc.queryForList("SHOW INDEX FROM `$safe`")
        return raw.map { row ->
            val m = LinkedHashMap<String, Any?>(row)
            m["Cardinality"]?.let { m["Cardinality"] = (it as Number).toLong().toString() }
            m
        }
    }

    // GetCreateSQL —— SHOW CREATE TABLE
    fun getCreateSql(tableName: String): Map<String, Any?> {
        val safe = validateTableName(tableName)
        val row = jdbc.queryForList("SHOW CREATE TABLE `$safe`").firstOrNull()
            ?: throw ApiException("表不存在", 500)
        return linkedMapOf(
            "tableName" to safe,
            "createSql" to row["Create Table"],
        )
    }

    // GetTableData —— 分页 + 过滤 + 排序的表数据浏览（对齐 Go GetTableDataFiltered）
    fun getTableData(
        tableName: String,
        pageNum: Int,
        pageSize: Int,
        filterColumn: String?,
        filterValue: String?,
        filterMode: String?,
        orderByColumn: String?,
        isAsc: String?,
    ): Map<String, Any?> {
        val safe = validateTableName(tableName)
        val page = if (pageNum < 1) 1 else pageNum
        val size = if (pageSize < 1 || pageSize > 1000) 100 else pageSize

        // WHERE
        var whereClause = ""
        val whereArgs = ArrayList<Any>()
        if (!filterColumn.isNullOrBlank() && !filterValue.isNullOrBlank()) {
            val safeCol = validateColumnName(safe, filterColumn)
            if (filterMode == "exact") {
                whereClause = "WHERE `$safeCol` = ?"
                whereArgs.add(filterValue)
            } else {
                whereClause = "WHERE `$safeCol` LIKE ?"
                whereArgs.add("%$filterValue%")
            }
        }

        // COUNT
        val total = jdbc.queryForObject(
            "SELECT COUNT(*) FROM `$safe` $whereClause", Long::class.java, *whereArgs.toTypedArray(),
        ) ?: 0L

        // ORDER BY（带主键稳定排序）
        val pkCols = getPrimaryKeyColumns(safe)
        var orderClause = ""
        if (!orderByColumn.isNullOrBlank()) {
            val safeOrderCol = validateColumnName(safe, orderByColumn)
            val direction = if (isAsc == "ascending") "ASC" else "DESC"
            orderClause = "ORDER BY `$safeOrderCol` $direction"
            for (pk in pkCols) if (pk != safeOrderCol) orderClause += ", `$pk` $direction"
        } else if (pkCols.isNotEmpty()) {
            orderClause = "ORDER BY " + pkCols.joinToString(", ") { "`$it` ASC" }
        }

        // 数据查询
        val offset = (page - 1) * size
        val queryArgs = ArrayList<Any>(whereArgs)
        queryArgs.add(size)
        queryArgs.add(offset)
        val rows = jdbc.queryForList(
            "SELECT * FROM `$safe` $whereClause $orderClause LIMIT ? OFFSET ?", *queryArgs.toTypedArray(),
        )

        // 列名列表
        val columns: List<String> = if (rows.isNotEmpty()) {
            rows[0].keys.toList()
        } else {
            jdbc.queryForList(
                "SELECT COLUMN_NAME FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? ORDER BY ORDINAL_POSITION",
                String::class.java, safe,
            )
        }

        return linkedMapOf(
            "rows" to rows,
            "total" to total,
            "columns" to columns,
        )
    }

    private fun getPrimaryKeyColumns(tableName: String): List<String> =
        jdbc.queryForList(
            "SELECT COLUMN_NAME FROM information_schema.KEY_COLUMN_USAGE WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? AND CONSTRAINT_NAME = 'PRIMARY' ORDER BY ORDINAL_POSITION",
            String::class.java, tableName,
        )
}
