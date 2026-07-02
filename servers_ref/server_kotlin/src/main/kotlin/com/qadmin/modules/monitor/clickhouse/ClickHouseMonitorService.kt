package com.qadmin.modules.monitor.clickhouse

import com.qadmin.common.ApiException
import com.qadmin.config.AppProps
import com.qadmin.shared.ClickHouseClient
import org.slf4j.LoggerFactory
import org.springframework.stereotype.Service
import java.io.File
import java.nio.file.Paths

// ClickHouse 监控管理服务（对齐 NestJS server/src/modules/monitor/mon_clickhouse.service.ts）。
// 9 个方法：tables / columns / tableData / createSql / ddlContent / overview / schemaSnapshot / schemaDiff / executeDdl。
// 走共享 ClickHouseClient（HTTP 接口），CH 不可用时各方法抛 ClickHouseUnavailableException(→503)；
// overview 例外：捕获后返回 connected=false（供 dashboard 卡片降级，不阻塞其他卡片）。
@Service
class ClickHouseMonitorService(
    private val clickhouse: ClickHouseClient,
    private val props: AppProps,
) {
    private val log = LoggerFactory.getLogger(javaClass)

    private val limit = 500

    private val database get() = props.clickhouse.database

    // ========== 验证 ==========

    private fun validateTableName(tableName: String): String {
        val rows = clickhouse.query(
            "SELECT name FROM system.tables WHERE database = currentDatabase() AND name = {name:String}",
            mapOf("name" to tableName),
        )
        if (rows.isEmpty()) throw ApiException("表不存在", 500)
        return rows[0]["name"].toString()
    }

    private fun validateColumnName(tableName: String, columnName: String): String {
        val rows = clickhouse.query(
            "SELECT name FROM system.columns WHERE database = currentDatabase() AND table = {t:String} AND name = {n:String}",
            mapOf("t" to tableName, "n" to columnName),
        )
        if (rows.isEmpty()) throw ApiException("列不存在", 500)
        return rows[0]["name"].toString()
    }

    // ========== 表概览 ==========

    fun getTables(): List<Map<String, Any?>> {
        val tables = clickhouse.query(
            """
            SELECT
              name AS tableName,
              engine,
              total_rows AS totalRows,
              total_bytes AS totalBytes,
              partition_key AS partitionKey,
              sorting_key AS sortingKey,
              primary_key AS primaryKey,
              metadata_modification_time AS metadataModificationTime
            FROM system.tables
            WHERE database = currentDatabase()
              AND engine NOT IN ('MaterializedView', 'View')
            ORDER BY name
            """.trimIndent(),
        )
        val parts = clickhouse.query(
            """
            SELECT
              table AS tableName,
              count() AS partitionCount,
              sum(rows) AS activeRows,
              sum(bytes_on_disk) AS diskBytes,
              min(min_date) AS minDate,
              max(max_date) AS maxDate
            FROM system.parts
            WHERE database = currentDatabase() AND active = 1
            GROUP BY table
            ORDER BY table
            """.trimIndent(),
        )
        val partsMap = parts.associateBy { it["tableName"].toString() }

        return tables.map { t ->
            val p = partsMap[t["tableName"].toString()]
            linkedMapOf(
                "tableName" to t["tableName"],
                "engine" to t["engine"],
                "totalRows" to num(t["totalRows"]),
                "totalBytes" to num(t["totalBytes"]),
                "partitionKey" to t["partitionKey"],
                "sortingKey" to t["sortingKey"],
                "primaryKey" to t["primaryKey"],
                "metadataModificationTime" to t["metadataModificationTime"],
                "partitionCount" to (p?.let { num(it["partitionCount"]) } ?: 0L),
                "activeRows" to (p?.let { num(it["activeRows"]) } ?: 0L),
                "diskBytes" to (p?.let { num(it["diskBytes"]) } ?: 0L),
                "minDate" to (p?.get("minDate") ?: ""),
                "maxDate" to (p?.get("maxDate") ?: ""),
            )
        }
    }

    // ========== Dashboard 概览（CH 不可用返回 connected=false，不抛） ==========

    fun getOverview(): Map<String, Any?> {
        try {
            val meta = clickhouse.query(
                "SELECT version() AS version, toString(uptime()) AS uptime, currentDatabase() AS db",
            )
            val parts = clickhouse.query(
                """
                SELECT table AS tableName, sum(rows) AS rows, sum(bytes_on_disk) AS bytes
                FROM system.parts
                WHERE database = currentDatabase() AND active = 1
                GROUP BY table
                ORDER BY bytes DESC
                """.trimIndent(),
            )
            val totalRows = parts.sumOf { num(it["rows"]) }
            val totalBytes = parts.sumOf { num(it["bytes"]) }
            val uptimeSeconds = num(meta.firstOrNull()?.get("uptime"))
            val days = uptimeSeconds / 86400
            val hours = (uptimeSeconds % 86400) / 3600
            val minutes = (uptimeSeconds % 3600) / 60
            return linkedMapOf(
                "connected" to true,
                "version" to (meta.firstOrNull()?.get("version") ?: ""),
                "database" to (meta.firstOrNull()?.get("db") ?: ""),
                "uptime" to "${days}天${hours}小时${minutes}分钟",
                "tableCount" to parts.size,
                "totalRows" to totalRows,
                "totalBytes" to totalBytes,
                "topTables" to parts.take(5).map { linkedMapOf("tableName" to it["tableName"], "rows" to num(it["rows"]), "bytes" to num(it["bytes"])) },
            )
        } catch (e: Exception) {
            log.warn("[clickhouse] overview 采集失败(降级): {}", e.message)
            return linkedMapOf(
                "connected" to false, "version" to "", "database" to "", "uptime" to "",
                "tableCount" to 0, "totalRows" to 0L, "totalBytes" to 0L, "topTables" to emptyList<Any>(),
            )
        }
    }

    // ========== 列信息 ==========

    fun getColumns(tableName: String): List<Map<String, Any?>> {
        val safe = validateTableName(tableName)
        return clickhouse.query(
            """
            SELECT
              name AS columnName,
              type AS columnType,
              default_kind AS defaultKind,
              default_expression AS defaultExpression,
              comment,
              is_in_sorting_key AS isInSortingKey,
              is_in_primary_key AS isInPrimaryKey,
              is_in_partition_key AS isInPartitionKey
            FROM system.columns
            WHERE database = currentDatabase() AND table = {t:String}
            ORDER BY position
            """.trimIndent(),
            mapOf("t" to safe),
        )
    }

    // ========== 数据浏览（分页 + 过滤 + 排序） ==========

    fun getTableData(
        tableName: String,
        filterColumn: String?,
        filterValue: String?,
        filterMode: String?,
        orderByColumn: String?,
        isAsc: String?,
        skip: Int,
        take: Int,
    ): Map<String, Any?> {
        val safe = validateTableName(tableName)

        val tableInfo = clickhouse.query(
            "SELECT sorting_key AS sortingKey FROM system.tables WHERE database = currentDatabase() AND name = {t:String}",
            mapOf("t" to safe),
        ).firstOrNull()

        var whereClause = ""
        val params = LinkedHashMap<String, Any?>()
        if (!filterColumn.isNullOrBlank() && !filterValue.isNullOrBlank()) {
            val safeCol = validateColumnName(safe, filterColumn)
            if (filterMode == "exact") {
                whereClause = "WHERE `$safeCol` = {filterVal:String}"
                params["filterVal"] = filterValue
            } else {
                whereClause = "WHERE toString(`$safeCol`) LIKE {filterVal:String}"
                params["filterVal"] = "%$filterValue%"
            }
        }

        var orderClause = ""
        if (!orderByColumn.isNullOrBlank()) {
            val safeOrderCol = validateColumnName(safe, orderByColumn)
            val direction = if (isAsc == "ascending") "ASC" else "DESC"
            orderClause = "ORDER BY `$safeOrderCol` $direction"
        } else {
            val sortingKey = tableInfo?.get("sortingKey")?.toString()
            if (!sortingKey.isNullOrBlank()) orderClause = "ORDER BY $sortingKey"
        }

        val lim = if (take > 0) take else limit
        val off = if (skip > 0) skip else 0

        val countRows = clickhouse.query("SELECT count() AS total FROM `$safe` $whereClause", params)
        val dataParams = LinkedHashMap(params).apply { put("lim", lim); put("off", off) }
        val rows = clickhouse.query(
            "SELECT * FROM `$safe` $whereClause $orderClause LIMIT {lim:UInt32} OFFSET {off:UInt32}",
            dataParams,
        )

        val total = num(countRows.firstOrNull()?.get("total"))

        val columns: List<String> = if (rows.isNotEmpty()) {
            rows[0].keys.toList()
        } else {
            clickhouse.query(
                "SELECT name AS columnName FROM system.columns WHERE database = currentDatabase() AND table = {t:String} ORDER BY position",
                mapOf("t" to safe),
            ).map { it["columnName"].toString() }
        }

        return linkedMapOf("rows" to rows, "total" to total, "columns" to columns)
    }

    // ========== 建表语句 ==========

    fun getCreateSql(tableName: String): Map<String, Any?> {
        val safe = validateTableName(tableName)
        val rows = clickhouse.query("SHOW CREATE TABLE `$safe`")
        return linkedMapOf("tableName" to safe, "createSql" to (rows.firstOrNull()?.get("statement") ?: ""))
    }

    // ========== DDL 文件 ==========

    private fun readDdlFile(): String {
        val dir = props.clickhouse.ddlDir.ifBlank {
            Paths.get(System.getProperty("user.dir"), "..", "..", "server_data", "shared", "clickhouse").toString()
        }
        val ddlFile = File(dir, "clickhouse_ddl.sql")
        try {
            val raw = ddlFile.readText(Charsets.UTF_8)
            // DDL 用 __DB__ 占位模板，按当前库名替换
            return raw.replace("__DB__", database)
        } catch (e: Exception) {
            log.error("读取 clickhouse_ddl.sql 失败: ${ddlFile.absolutePath}", e)
            throw ApiException("clickhouse_ddl.sql 文件不存在", 500)
        }
    }

    fun getDdlContent(): Map<String, Any?> = linkedMapOf("content" to readDdlFile(), "database" to database)

    // ========== 执行 DDL ==========

    fun executeDdl(): Map<String, Any?> {
        val content = readDdlFile()
        val currentDb = database
        val statements = splitSqlStatements(content)

        var total = statements.size
        var executed = 0
        var skipped = 0
        val warnings = ArrayList<String>()
        val errors = ArrayList<Map<String, String>>()
        val skippedCloneTables = HashSet<String>()

        for (stmt in statements) {
            val targetDb = extractTargetDatabase(stmt)

            if (Regex("^\\s*CREATE\\s+DATABASE\\b", RegexOption.IGNORE_CASE).containsMatchIn(stmt)) { skipped++; continue }
            if (targetDb != null && targetDb != currentDb) { skipped++; continue }
            if (targetDb == null) { skipped++; continue }

            val alterDbTable = Regex("ALTER\\s+TABLE\\s+(\\w+\\.\\w+)", RegexOption.IGNORE_CASE).find(stmt)
            if (alterDbTable != null && skippedCloneTables.contains(alterDbTable.groupValues[1])) { skipped++; continue }

            val cloneMatch = Regex("CREATE\\s+TABLE\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?(\\w+\\.\\w+)\\s+AS\\s+(\\w+)\\.(\\w+)", RegexOption.IGNORE_CASE).find(stmt)
            if (cloneMatch != null) {
                val fullTarget = cloneMatch.groupValues[1]
                val sourceDb = cloneMatch.groupValues[2]
                val sourceTable = cloneMatch.groupValues[3]
                val sourceKey = "$sourceDb.$sourceTable"
                val sourceStmt = statements.firstOrNull {
                    val m = Regex("CREATE\\s+TABLE\\s+(?:IF\\s+NOT\\s+EXISTS\\s+)?(\\w+\\.\\w+)\\s*\\(", RegexOption.IGNORE_CASE).find(it)
                    m != null && m.groupValues[1] == sourceKey
                }
                if (sourceStmt != null) {
                    val rewritten = sourceStmt.replace(Regex("\\b$sourceDb\\.$sourceTable\\b"), fullTarget)
                    try {
                        clickhouse.command(rewritten)
                        executed++
                    } catch (e: Exception) {
                        log.error("执行 DDL(clone) 失败", e)
                        errors.add(mapOf("sql" to (if (rewritten.length > 200) rewritten.take(200) + "..." else rewritten), "error" to (e.message ?: "")))
                        skippedCloneTables.add(fullTarget)
                    }
                    continue
                }
                skipped++
                skippedCloneTables.add(fullTarget)
                warnings.add("跳过: DDL 中无 $sourceKey 的完整建表定义")
                continue
            }

            try {
                clickhouse.command(stmt)
                executed++
            } catch (e: Exception) {
                log.error("执行 DDL 失败", e)
                errors.add(mapOf("sql" to (if (stmt.length > 200) stmt.take(200) + "..." else stmt), "error" to (e.message ?: "")))
            }
        }

        // 自动补列
        val diff = getSchemaDiff()
        @Suppress("UNCHECKED_CAST")
        val diffs = diff["diffs"] as List<Map<String, Any?>>
        for (tableDiff in diffs) {
            if (tableDiff["status"] == "missing") continue
            val tName = tableDiff["tableName"].toString()
            @Suppress("UNCHECKED_CAST")
            val missingColumns = tableDiff["missingColumns"] as List<Map<String, Any?>>
            for (col in missingColumns) {
                val defaultKind = col["defaultKind"]?.toString() ?: ""
                val defaultExpression = col["defaultExpression"]?.toString() ?: ""
                val defaultClause = if (defaultKind.isNotEmpty()) " $defaultKind $defaultExpression" else ""
                val alterSql = "ALTER TABLE `$currentDb`.`$tName` ADD COLUMN IF NOT EXISTS `${col["name"]}` ${col["type"]}$defaultClause"
                total++
                try {
                    clickhouse.command(alterSql)
                    executed++
                } catch (e: Exception) {
                    log.error("自动补列失败", e)
                    errors.add(mapOf("sql" to alterSql, "error" to (e.message ?: "")))
                }
            }
            @Suppress("UNCHECKED_CAST")
            for (tc in tableDiff["typeChanges"] as List<Map<String, Any?>>) warnings.add("$tName.${tc["name"]} 类型不一致(期望 ${tc["expected"]}, 实际 ${tc["actual"]}), 需手动 MODIFY COLUMN")
            @Suppress("UNCHECKED_CAST")
            for (dc in tableDiff["defaultChanges"] as List<Map<String, Any?>>) warnings.add("$tName.${dc["name"]} 默认值不一致(期望 ${dc["expected"]}, 实际 ${dc["actual"]}), 需手动 MODIFY COLUMN")
            (tableDiff["engineDiff"] as? Map<*, *>)?.let { warnings.add("$tName 引擎不一致(期望 ${it["expected"]}, 实际 ${it["actual"]}), 需手动重建表") }
            (tableDiff["sortingKeyDiff"] as? Map<*, *>)?.let { warnings.add("$tName 排序键不一致(期望 ${it["expected"]}, 实际 ${it["actual"]}), 需手动重建表") }
            (tableDiff["partitionKeyDiff"] as? Map<*, *>)?.let { warnings.add("$tName 分区键不一致(期望 ${it["expected"]}, 实际 ${it["actual"]}), 需手动重建表") }
            (tableDiff["ttlDiff"] as? Map<*, *>)?.let { warnings.add("$tName TTL 不一致(期望 ${it["expected"]}, 实际 ${it["actual"]}), 需手动 MODIFY TTL") }
            @Suppress("UNCHECKED_CAST")
            val extraColumns = tableDiff["extraColumns"] as List<String>
            if (extraColumns.isNotEmpty()) warnings.add("$tName 实际多出列 ${extraColumns.joinToString(", ")}(DDL 未定义, 不自动删除)")
        }

        @Suppress("UNCHECKED_CAST")
        val mvDiffs = diff["mvDiffs"] as List<Map<String, Any?>>
        for (mv in mvDiffs) {
            when (mv["status"]) {
                "missing" -> warnings.add("物化视图 ${mv["name"]} 缺失(DDL 有定义但库中没有), 需手动创建")
                "drift" -> {
                    (mv["toTableDiff"] as? Map<*, *>)?.let { warnings.add("物化视图 ${mv["name"]} 目标表不一致(期望 ${it["expected"]}, 实际 ${it["actual"]}), 需手动重建") }
                    (mv["selectDiff"] as? Map<*, *>)?.let { warnings.add("物化视图 ${mv["name"]} SELECT 不一致, 需手动重建") }
                }
            }
        }
        @Suppress("UNCHECKED_CAST")
        val unexpectedTables = diff["unexpectedTables"] as List<String>
        if (unexpectedTables.isNotEmpty()) warnings.add("DDL 外的额外表: ${unexpectedTables.joinToString(", ")}(不自动删除)")
        @Suppress("UNCHECKED_CAST")
        val unexpectedMvs = diff["unexpectedMvs"] as List<String>
        if (unexpectedMvs.isNotEmpty()) warnings.add("DDL 外的额外物化视图: ${unexpectedMvs.joinToString(", ")}(不自动删除)")

        log.info("DDL 执行完成: executed=$executed, skipped=$skipped, warnings=${warnings.size}, errors=${errors.size}")
        return linkedMapOf(
            "total" to total, "executed" to executed, "skipped" to skipped,
            "warnings" to warnings, "errors" to errors,
        )
    }

    // ========== Schema 快照 ==========

    fun getSchemaSnapshot(): Map<String, Any?> {
        val tables = clickhouse.query(
            """
            SELECT
              name AS tableName, engine, engine_full AS engineFull,
              partition_key AS partitionKey, sorting_key AS sortingKey,
              primary_key AS primaryKey, sampling_key AS samplingKey,
              create_table_query AS createTableQuery
            FROM system.tables
            WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View')
            ORDER BY name
            """.trimIndent(),
        )
        val allColumns = clickhouse.query(
            """
            SELECT table AS tableName, name, type, default_kind AS defaultKind, default_expression AS defaultExpression
            FROM system.columns WHERE database = currentDatabase()
            ORDER BY table, position
            """.trimIndent(),
        )

        val columnsByTable = LinkedHashMap<String, MutableList<Map<String, Any?>>>()
        for (col in allColumns) {
            columnsByTable.getOrPut(col["tableName"].toString()) { ArrayList() }
                .add(linkedMapOf("name" to col["name"], "type" to col["type"], "defaultKind" to col["defaultKind"], "defaultExpression" to col["defaultExpression"]))
        }

        return linkedMapOf(
            "database" to database,
            "tables" to tables.map { t ->
                val createTableQuery = t["createTableQuery"]?.toString() ?: ""
                val ttlMatch = Regex("TTL\\s+(.+?)(?:\\s+SETTINGS|\\s*$)", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL)).find(createTableQuery)
                linkedMapOf(
                    "tableName" to t["tableName"],
                    "engine" to t["engine"], "engineFull" to t["engineFull"],
                    "partitionKey" to t["partitionKey"], "sortingKey" to t["sortingKey"],
                    "primaryKey" to t["primaryKey"], "samplingKey" to t["samplingKey"],
                    "ttlExpression" to (ttlMatch?.groupValues?.get(1)?.trim() ?: ""),
                    "columns" to (columnsByTable[t["tableName"].toString()] ?: emptyList<Any>()),
                    "createTableSql" to createTableQuery,
                )
            },
        )
    }

    // ========== Schema Diff ==========

    fun getSchemaDiff(): Map<String, Any?> {
        val content = readDdlFile()
        val currentDb = database

        val expectedTables = parseDdlForDatabase(content, currentDb)
        val expectedMvs = parseDdlMaterializedViews(content, currentDb)

        val actualTables = clickhouse.query(
            """
            SELECT name, engine, engine_full AS engineFull, partition_key AS partitionKey,
                   sorting_key AS sortingKey, create_table_query AS createTableQuery
            FROM system.tables WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View')
            """.trimIndent(),
        )
        val actualColumns = clickhouse.query(
            """
            SELECT table, name, type, default_kind AS defaultKind, default_expression AS defaultExpression
            FROM system.columns WHERE database = currentDatabase() ORDER BY table, position
            """.trimIndent(),
        )
        val actualMvs = clickhouse.query(
            """
            SELECT name, create_table_query AS createTableQuery
            FROM system.tables WHERE database = currentDatabase() AND engine = 'MaterializedView'
            """.trimIndent(),
        )

        val actualTableMap = actualTables.associateBy { it["name"].toString() }
        val actualColMap = LinkedHashMap<String, MutableList<Map<String, Any?>>>()
        for (col in actualColumns) {
            actualColMap.getOrPut(col["table"].toString()) { ArrayList() }
                .add(mapOf("name" to col["name"].toString(), "type" to col["type"].toString(), "defaultKind" to (col["defaultKind"]?.toString() ?: ""), "defaultExpression" to (col["defaultExpression"]?.toString() ?: "")))
        }

        val diffs = ArrayList<Map<String, Any?>>()
        for ((tableName, expected) in expectedTables) {
            val actualTable = actualTableMap[tableName]
            if (actualTable == null) {
                diffs.add(linkedMapOf(
                    "tableName" to tableName, "status" to "missing",
                    "missingColumns" to expected.columns.map { colToMap(it) }, "typeChanges" to emptyList<Any>(),
                    "defaultChanges" to emptyList<Any>(), "extraColumns" to emptyList<String>(),
                    "engineDiff" to null, "sortingKeyDiff" to null, "partitionKeyDiff" to null, "ttlDiff" to null,
                ))
                continue
            }

            val actualCols = actualColMap[tableName] ?: emptyList()
            val actualColByName = actualCols.associateBy { it["name"].toString() }

            val missingColumns = ArrayList<Map<String, Any?>>()
            val typeChanges = ArrayList<Map<String, Any?>>()
            val defaultChanges = ArrayList<Map<String, Any?>>()

            for (expCol in expected.columns) {
                val actual = actualColByName[expCol.name]
                if (actual == null) {
                    missingColumns.add(colToMap(expCol))
                } else {
                    if (normalizeType(expCol.type) != normalizeType(actual["type"].toString())) {
                        typeChanges.add(mapOf("name" to expCol.name, "expected" to expCol.type, "actual" to actual["type"]))
                    }
                    val expDef = listOf(expCol.defaultKind, expCol.defaultExpression).filter { it.isNotEmpty() }.joinToString(" ")
                    val actDef = listOf(actual["defaultKind"].toString(), actual["defaultExpression"].toString()).filter { it.isNotEmpty() }.joinToString(" ")
                    if (normalizeDefault(expDef) != normalizeDefault(actDef)) {
                        defaultChanges.add(mapOf("name" to expCol.name, "expected" to (expDef.ifEmpty { "(none)" }), "actual" to (actDef.ifEmpty { "(none)" })))
                    }
                }
            }

            val expectedColNames = expected.columns.map { it.name }.toSet()
            val extraColumns = actualCols.filter { it["name"].toString() !in expectedColNames }.map { it["name"].toString() }

            val actualEnginePart = extractEnginePart(actualTable["engineFull"]?.toString() ?: "")
            val engineDiff = if (normalizeEngine(expected.engineFull) != normalizeEngine(actualEnginePart)) mapOf("expected" to expected.engineFull, "actual" to actualEnginePart) else null
            val actualSorting = actualTable["sortingKey"]?.toString() ?: ""
            val sortingKeyDiff = if (expected.sortingKey.isNotEmpty() && normalizeKey(expected.sortingKey) != normalizeKey(actualSorting)) mapOf("expected" to expected.sortingKey, "actual" to actualSorting) else null
            val actualPartition = actualTable["partitionKey"]?.toString() ?: ""
            val partitionKeyDiff = if (expected.partitionKey.isNotEmpty() && normalizeKey(expected.partitionKey) != normalizeKey(actualPartition)) mapOf("expected" to expected.partitionKey, "actual" to actualPartition) else null

            val actualTtl = extractTtlFromCreateQuery(actualTable["createTableQuery"]?.toString() ?: "")
            val ttlDiff = if ((expected.ttl.isNotEmpty() || actualTtl.isNotEmpty()) && normalizeTtl(expected.ttl) != normalizeTtl(actualTtl)) mapOf("expected" to (expected.ttl.ifEmpty { "(none)" }), "actual" to (actualTtl.ifEmpty { "(none)" })) else null

            val hasDrift = missingColumns.isNotEmpty() || typeChanges.isNotEmpty() || defaultChanges.isNotEmpty() || extraColumns.isNotEmpty() ||
                engineDiff != null || sortingKeyDiff != null || partitionKeyDiff != null || ttlDiff != null
            diffs.add(linkedMapOf(
                "tableName" to tableName, "status" to (if (hasDrift) "drift" else "ok"),
                "missingColumns" to missingColumns, "typeChanges" to typeChanges, "defaultChanges" to defaultChanges,
                "extraColumns" to extraColumns, "engineDiff" to engineDiff, "sortingKeyDiff" to sortingKeyDiff,
                "partitionKeyDiff" to partitionKeyDiff, "ttlDiff" to ttlDiff,
            ))
        }

        val expectedNames = expectedTables.keys
        val unexpectedTables = actualTables.filter { it["name"].toString() !in expectedNames }.map { it["name"].toString() }

        val actualMvMap = actualMvs.associateBy { it["name"].toString() }
        val mvDiffs = ArrayList<Map<String, Any?>>()
        for (expected in expectedMvs) {
            val actual = actualMvMap[expected.name]
            if (actual == null) {
                mvDiffs.add(linkedMapOf("name" to expected.name, "status" to "missing", "toTableDiff" to null, "selectDiff" to null))
                continue
            }
            val createQuery = actual["createTableQuery"]?.toString() ?: ""
            val actualTo = extractMvToTable(createQuery)
            val toTableDiff = if (expected.toTable.isNotEmpty() && actualTo.isNotEmpty() && normalizeKey(expected.toTable) != normalizeKey(actualTo)) mapOf("expected" to expected.toTable, "actual" to actualTo) else null
            val actualSelect = normalizeMvSelect(extractMvSelect(createQuery))
            val expectedSelect = normalizeMvSelect(expected.selectBody)
            val selectDiff = if (expectedSelect.isNotEmpty() && actualSelect.isNotEmpty() && expectedSelect != actualSelect) mapOf("expected" to expected.selectBody, "actual" to extractMvSelect(createQuery)) else null
            val hasDrift = toTableDiff != null || selectDiff != null
            mvDiffs.add(linkedMapOf("name" to expected.name, "status" to (if (hasDrift) "drift" else "ok"), "toTableDiff" to toTableDiff, "selectDiff" to selectDiff))
        }

        val expectedMvNames = expectedMvs.map { it.name }.toSet()
        val unexpectedMvs = actualMvs.filter { it["name"].toString() !in expectedMvNames }.map { it["name"].toString() }

        return linkedMapOf("database" to currentDb, "diffs" to diffs, "unexpectedTables" to unexpectedTables, "mvDiffs" to mvDiffs, "unexpectedMvs" to unexpectedMvs)
    }

    // CH HTTP 在 JSONEachRow 下把 UInt64/Int64 序列化为字符串，统一转 Long
    private fun num(v: Any?): Long = when (v) {
        null -> 0L
        is Number -> v.toLong()
        else -> v.toString().toDoubleOrNull()?.toLong() ?: 0L
    }

    private fun colToMap(c: ParsedColumn): Map<String, Any?> =
        mapOf("name" to c.name, "type" to c.type, "defaultKind" to c.defaultKind, "defaultExpression" to c.defaultExpression)
}
