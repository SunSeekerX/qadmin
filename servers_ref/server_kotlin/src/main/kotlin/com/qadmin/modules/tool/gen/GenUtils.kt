package com.qadmin.modules.tool.gen

// 代码生成纯函数工具：命名转换 + 类型映射 + 默认推断（不碰 DB/HTTP）。逐一对齐 NestJS gen_utils.ts。
object GenUtils {

    // 实体基类已提供的列（生成实体/DTO 时跳过），等价 BaseEntity
    val BASE_COLUMNS = setOf("create_time", "update_time", "create_by", "update_by", "remark", "version", "del_flag", "tenant_id")

    // 导入表名时尝试剥离的前缀
    private val STRIP_PREFIXES = listOf("sys_", "biz_", "infra_", "gen_", "t_")

    fun stripTablePrefix(tableName: String): String {
        for (prefix in STRIP_PREFIXES) if (tableName.startsWith(prefix)) return tableName.substring(prefix.length)
        return tableName
    }

    // snake_case → camelCase
    fun toCamelCase(str: String): String =
        Regex("_([a-z0-9])").replace(str) { it.groupValues[1].uppercase() }

    // snake_case → PascalCase
    fun toPascalCase(str: String): String {
        val camel = toCamelCase(str)
        return if (camel.isEmpty()) camel else camel[0].uppercaseChar() + camel.substring(1)
    }

    // MySQL 列类型 → RuoYi Java 类型（前端字段编辑下拉用的就是这套值）
    fun mysqlToJavaType(columnType: String): String {
        val type = columnType.lowercase()
        if (type.startsWith("bigint")) return "Long"
        if (type.startsWith("int") || type.startsWith("tinyint") || type.startsWith("smallint") || type.startsWith("mediumint")) return "Integer"
        if (type.startsWith("decimal") || type.startsWith("numeric")) return "BigDecimal"
        if (type.startsWith("float") || type.startsWith("double")) return "Double"
        if (type.startsWith("bit") || type.startsWith("bool")) return "Boolean"
        if (type.startsWith("date") || type.startsWith("time") || type.startsWith("timestamp") || type.startsWith("year")) return "Date"
        return "String"
    }

    // Java 类型 → TypeScript 类型（前端产物用）
    fun javaToTsType(javaType: String): String {
        if (javaType == "Long" || javaType == "Integer" || javaType == "Double" || javaType == "BigDecimal") return "number"
        if (javaType == "Boolean") return "boolean"
        if (javaType == "Date") return "Date"
        return "string"
    }

    // Java 类型 → Kotlin 类型（Kotlin 后端产物用）
    fun javaToKotlinType(javaType: String): String = when (javaType) {
        "Long" -> "Long"
        "Integer" -> "Int"
        "Double" -> "Double"
        "BigDecimal" -> "java.math.BigDecimal"
        "Boolean" -> "Boolean"
        "Date" -> "java.time.LocalDateTime"
        else -> "String"
    }

    // 解析 varchar(64) → 64
    fun parseColumnLength(columnType: String): Int? {
        val match = Regex("\\((\\d+)\\)").find(columnType) ?: return null
        return match.groupValues[1].toIntOrNull()
    }

    // 按列名 + Java 类型推断前端展示控件类型
    fun inferHtmlType(columnName: String, javaType: String, isText: Boolean): String {
        val name = columnName.lowercase()
        if (Regex("(image|avatar|photo|cover|icon)").containsMatchIn(name)) return "imageUpload"
        if (Regex("(file|attachment)").containsMatchIn(name)) return "fileUpload"
        if (isText || Regex("(content|detail|description|remark|intro)").containsMatchIn(name)) return "textarea"
        if (javaType == "Date") return "datetime"
        if (Regex("(type|status|sex|gender|state|level|flag)$").containsMatchIn(name) || name.startsWith("is_")) return "select"
        return "input"
    }

    // 是否文本大字段
    fun isTextType(columnType: String): Boolean = Regex("text|json|blob", RegexOption.IGNORE_CASE).containsMatchIn(columnType)
}
