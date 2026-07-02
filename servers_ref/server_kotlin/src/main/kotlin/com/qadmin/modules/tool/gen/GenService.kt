package com.qadmin.modules.tool.gen

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.core.metadata.OrderItem
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import org.springframework.jdbc.core.JdbcTemplate
import org.springframework.stereotype.Service

// 代码生成服务（对齐 NestJS GenService）。
// information_schema 用 DATABASE() 取当前库，避免依赖配置库名（与 DatabaseService 同一口径）。
@Service
class GenService(
    private val tableMapper: GenTableMapper,
    private val columnMapper: GenTableColumnMapper,
    private val jdbc: JdbcTemplate,
) {

    // 已导入的生成表分页（table_id 倒序）
    fun list(dto: GenTableListDto): Pair<List<GenTableEntity>, Long> {
        val page: Page<GenTableEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.desc("table_id"))
        val wrapper = QueryWrapper<GenTableEntity>()
        if (!dto.tableName.isNullOrBlank()) wrapper.like("table_name", dto.tableName)
        if (!dto.tableComment.isNullOrBlank()) wrapper.like("table_comment", dto.tableComment)
        val result = tableMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 数据库中尚未导入的表（读 information_schema，手动分页，对齐 NestJS listDbTables）
    fun listDbTables(dto: DbTableListDto): Pair<List<Map<String, Any?>>, Long> {
        val params = ArrayList<Any>()
        val sql = StringBuilder(
            "SELECT table_name AS tableName, table_comment AS tableComment, create_time AS createTime " +
                "FROM information_schema.tables " +
                "WHERE table_schema = DATABASE() AND table_name NOT IN ('gen_table', 'gen_table_column') " +
                "AND table_name NOT IN (SELECT table_name FROM gen_table)",
        )
        if (!dto.tableName.isNullOrBlank()) {
            sql.append(" AND table_name LIKE ?")
            params.add("%${dto.tableName}%")
        }
        if (!dto.tableComment.isNullOrBlank()) {
            sql.append(" AND table_comment LIKE ?")
            params.add("%${dto.tableComment}%")
        }
        sql.append(" ORDER BY create_time DESC")
        val all = jdbc.queryForList(sql.toString(), *params.toTypedArray())
        val skip = ((dto.pageNum.coerceAtLeast(1) - 1) * dto.pageSize).toInt()
        val take = dto.pageSize.coerceIn(1, 1000).toInt()
        val pageRows = if (skip >= all.size) emptyList() else all.subList(skip, minOf(skip + take, all.size))
        return pageRows.toList() to all.size.toLong()
    }

    // 表 + 字段详情（columns 挂载到实体，sort 升序）
    fun getInfo(tableId: Long): GenTableEntity {
        val table = tableMapper.selectById(tableId) ?: throw ApiException("生成配置不存在")
        table.columns = listColumns(tableId)
        return table
    }

    private fun listColumns(tableId: Long): List<GenTableColumnEntity> =
        columnMapper.selectList(QueryWrapper<GenTableColumnEntity>().eq("table_id", tableId).orderByAsc("sort"))

    // 导入表（从 DB 读结构，建 gen_table + gen_table_column）
    fun importTables(tableNames: List<String>) {
        for (tableName in tableNames) {
            if (tableName.isBlank()) continue
            val exist = tableMapper.selectOne(QueryWrapper<GenTableEntity>().eq("table_name", tableName).last("limit 1"))
            if (exist != null) continue
            val metaRows = jdbc.queryForList(
                "SELECT table_comment AS tableComment FROM information_schema.tables WHERE table_schema = DATABASE() AND table_name = ?",
                tableName,
            )
            val tableComment = (metaRows.firstOrNull()?.get("tableComment") as? String) ?: ""
            val stripped = GenUtils.stripTablePrefix(tableName)
            val businessName = GenUtils.toCamelCase(stripped)
            val table = GenTableEntity().apply {
                this.tableName = tableName
                this.tableComment = tableComment
                this.className = GenUtils.toPascalCase(stripped)
                this.businessName = businessName
                this.moduleName = "system"
                this.functionName = tableComment.ifBlank { businessName }
                this.functionAuthor = ""
                this.tplCategory = "crud"
                this.packageName = ""
                this.genType = "0"
                this.genPath = "/"
                this.treeCode = ""
                this.treeParentCode = ""
                this.treeName = ""
                this.subTableName = ""
                this.subTableFkName = ""
            }
            tableMapper.insert(table)
            val savedTableId = table.tableId ?: continue
            readDbColumns(tableName).forEachIndexed { idx, col ->
                columnMapper.insert(buildColumn(savedTableId, col, idx + 1))
            }
        }
    }

    // 修改生成配置（表字段 + 各列配置）
    fun update(dto: UpdateGenTableDto) {
        val tableId = dto.tableId ?: throw ApiException("生成配置不存在")
        val exist = tableMapper.selectById(tableId) ?: throw ApiException("生成配置不存在")
        exist.tableComment = dto.tableComment
        exist.className = dto.className
        exist.functionName = dto.functionName
        exist.functionAuthor = dto.functionAuthor
        exist.remark = dto.remark
        exist.genType = dto.genType
        exist.genPath = dto.genPath
        exist.moduleName = dto.moduleName
        exist.businessName = dto.businessName
        exist.packageName = dto.packageName
        exist.parentMenuId = dto.parentMenuId
        exist.tplCategory = dto.tplCategory
        exist.treeCode = dto.treeCode
        exist.treeName = dto.treeName
        exist.treeParentCode = dto.treeParentCode
        exist.subTableName = dto.subTableName
        exist.subTableFkName = dto.subTableFkName
        tableMapper.updateById(exist)
        for (col in dto.columns.orEmpty()) {
            val columnId = col.columnId ?: continue
            val existCol = columnMapper.selectById(columnId) ?: continue
            existCol.columnComment = col.columnComment
            existCol.javaType = col.javaType
            existCol.javaField = col.javaField
            existCol.isInsert = col.isInsert
            existCol.isEdit = col.isEdit
            existCol.isList = col.isList
            existCol.isQuery = col.isQuery
            existCol.isRequired = col.isRequired
            existCol.queryType = col.queryType
            existCol.htmlType = col.htmlType
            existCol.dictType = col.dictType
            existCol.sort = col.sort
            columnMapper.updateById(existCol)
        }
    }

    // 删除生成配置（表 + 字段，物理删除，IN 一条 SQL）
    fun delete(tableIds: List<Long>) {
        if (tableIds.isEmpty()) return
        tableMapper.deleteByIds(tableIds)
        columnMapper.delete(QueryWrapper<GenTableColumnEntity>().`in`("table_id", tableIds))
    }

    // 预览：返回 { 相对路径: 源码 }
    fun preview(tableId: Long): Map<String, String> {
        val table = getInfo(tableId)
        return GenTemplates.renderAll(table, table.columns.orEmpty())
    }

    // 单表生成产物（download/genCode 用）：返回 { 相对路径: 源码 }
    fun genFiles(tableName: String): Map<String, String> {
        val table = tableMapper.selectOne(QueryWrapper<GenTableEntity>().eq("table_name", tableName).last("limit 1"))
            ?: throw ApiException("未导入该表，请先导入")
        table.columns = listColumns(table.tableId!!)
        return GenTemplates.renderAll(table, table.columns.orEmpty())
    }

    // 多表生成产物（batchGenCode 用）：路径前加业务名目录，避免冲突
    fun genFilesMulti(tableNames: List<String>): Map<String, String> {
        val out = LinkedHashMap<String, String>()
        for (tableName in tableNames) {
            if (tableName.isBlank()) continue
            val table = tableMapper.selectOne(QueryWrapper<GenTableEntity>().eq("table_name", tableName).last("limit 1")) ?: continue
            table.columns = listColumns(table.tableId!!)
            val biz = table.businessName?.takeIf { it.isNotBlank() } ?: GenUtils.toCamelCase(GenUtils.stripTablePrefix(tableName))
            for ((rel, content) in GenTemplates.renderAll(table, table.columns.orEmpty())) out["$biz/$rel"] = content
        }
        return out
    }

    // 同步数据库：新增列补入，删除列移除，已有列配置保留（对齐 NestJS synchDb）
    fun synchDb(tableName: String) {
        val table = tableMapper.selectOne(QueryWrapper<GenTableEntity>().eq("table_name", tableName).last("limit 1"))
            ?: throw ApiException("未导入该表")
        val tableId = table.tableId!!
        val dbCols = readDbColumns(tableName)
        val existing = listColumns(tableId)
        val existingNames = existing.mapNotNull { it.columnName }.toSet()
        val dbNames = dbCols.mapNotNull { it["columnName"] as? String }.toSet()
        val toAdd = dbCols.filter { (it["columnName"] as? String) !in existingNames }
        toAdd.forEachIndexed { idx, col -> columnMapper.insert(buildColumn(tableId, col, existing.size + idx + 1)) }
        val removeIds = existing.filter { it.columnName !in dbNames }.mapNotNull { it.columnId }
        if (removeIds.isNotEmpty()) columnMapper.deleteByIds(removeIds)
    }

    // 读取某表的列结构（information_schema）
    private fun readDbColumns(tableName: String): List<Map<String, Any?>> =
        jdbc.queryForList(
            "SELECT column_name AS columnName, column_comment AS columnComment, column_type AS columnType, " +
                "is_nullable AS isNullable, column_key AS columnKey, extra AS extra " +
                "FROM information_schema.columns WHERE table_schema = DATABASE() AND table_name = ? ORDER BY ordinal_position",
            tableName,
        )

    // DB 列 → GenTableColumnEntity（含默认勾选/类型推断，对齐 NestJS buildColumn）
    private fun buildColumn(tableId: Long, dbCol: Map<String, Any?>, sort: Int): GenTableColumnEntity {
        val columnName = (dbCol["columnName"] as? String) ?: ""
        val columnType = (dbCol["columnType"] as? String) ?: ""
        val columnComment = (dbCol["columnComment"] as? String) ?: ""
        val columnKey = (dbCol["columnKey"] as? String) ?: ""
        val isNullable = (dbCol["isNullable"] as? String) ?: ""
        val extra = (dbCol["extra"] as? String) ?: ""
        val javaType = GenUtils.mysqlToJavaType(columnType)
        val isPk = if (columnKey == "PRI") "1" else "0"
        val isBase = columnName in GenUtils.BASE_COLUMNS
        return GenTableColumnEntity().apply {
            this.tableId = tableId
            this.columnName = columnName
            this.columnComment = columnComment
            this.columnType = columnType
            this.javaType = javaType
            this.javaField = GenUtils.toCamelCase(columnName)
            this.isPk = isPk
            this.isIncrement = if (extra.contains("auto_increment")) "1" else "0"
            this.isRequired = if (isNullable == "NO" && isPk != "1" && !isBase) "1" else "0"
            this.isInsert = if (isPk == "1") "0" else "1"
            this.isEdit = if (isPk == "1" || isBase) "0" else "1"
            this.isList = if (isBase) "0" else "1"
            this.isQuery = "0"
            this.queryType = "EQ"
            this.htmlType = GenUtils.inferHtmlType(columnName, javaType, GenUtils.isTextType(columnType))
            this.dictType = ""
            this.sort = sort
        }
    }
}
