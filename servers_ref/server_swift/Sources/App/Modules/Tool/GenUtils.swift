import Foundation

// 代码生成纯函数工具：命名转换 + 类型映射 + 默认推断（不碰 DB/HTTP）。
// 逐字对齐 NestJS gen_utils.ts / PHP GenUtils.php。
enum GenUtils {
    // 实体基类已提供的列（生成实体/DTO 时跳过），等价 BaseEntity
    static let baseColumns: Set<String> = ["create_time", "update_time", "create_by", "update_by", "remark", "version", "del_flag", "tenant_id"]

    // 导入表名时尝试剥离的前缀
    private static let stripPrefixes = ["sys_", "biz_", "infra_", "gen_", "t_"]

    static func isBaseColumn(_ name: String) -> Bool { baseColumns.contains(name) }

    static func stripTablePrefix(_ tableName: String) -> String {
        for prefix in stripPrefixes where tableName.hasPrefix(prefix) {
            return String(tableName.dropFirst(prefix.count))
        }
        return tableName
    }

    // snake_case → camelCase（_x → X，对齐 NestJS 正则 /_([a-z0-9])/）
    static func toCamelCase(_ str: String) -> String {
        var result = ""
        var upperNext = false
        for ch in str {
            if ch == "_" {
                upperNext = true
                continue
            }
            if upperNext {
                // 仅当下一位是小写字母/数字时大写（对齐 NestJS 正则捕获 [a-z0-9]）；否则保留下划线
                if ch.isLowercase || ch.isNumber {
                    result.append(Character(ch.uppercased()))
                } else {
                    result.append("_")
                    result.append(ch)
                }
                upperNext = false
            } else {
                result.append(ch)
            }
        }
        if upperNext { result.append("_") }
        return result
    }

    // snake_case → PascalCase
    static func toPascalCase(_ str: String) -> String {
        let camel = toCamelCase(str)
        guard let first = camel.first else { return camel }
        return first.uppercased() + camel.dropFirst()
    }

    // MySQL 列类型 → RuoYi Java 类型（前端字段编辑下拉用的就是这套值）
    static func mysqlToJavaType(_ columnType: String) -> String {
        let type = columnType.lowercased()
        if type.hasPrefix("bigint") { return "Long" }
        if type.hasPrefix("int") || type.hasPrefix("tinyint") || type.hasPrefix("smallint") || type.hasPrefix("mediumint") { return "Integer" }
        if type.hasPrefix("decimal") || type.hasPrefix("numeric") { return "BigDecimal" }
        if type.hasPrefix("float") || type.hasPrefix("double") { return "Double" }
        if type.hasPrefix("bit") || type.hasPrefix("bool") { return "Boolean" }
        if type.hasPrefix("date") || type.hasPrefix("time") || type.hasPrefix("timestamp") || type.hasPrefix("year") { return "Date" }
        return "String"
    }

    // Java 类型 → Swift 类型（生成 Swift VO 用）
    static func javaToSwiftType(_ javaType: String) -> String {
        switch javaType {
        case "Long", "Integer": return "Int"
        case "Double", "BigDecimal": return "Double"
        case "Boolean": return "Bool"
        case "Date": return "Date"
        default: return "String"
        }
    }

    // 解析 varchar(64) → 64
    static func parseColumnLength(_ columnType: String) -> Int? {
        guard let open = columnType.firstIndex(of: "("), let close = columnType.firstIndex(of: ")"), open < close else { return nil }
        let inner = columnType[columnType.index(after: open)..<close]
        return Int(inner)
    }

    // 按列名 + Java 类型推断前端展示控件类型
    static func inferHtmlType(_ columnName: String, _ javaType: String, _ isText: Bool) -> String {
        let name = columnName.lowercased()
        if matches(name, "(image|avatar|photo|cover|icon)") { return "imageUpload" }
        if matches(name, "(file|attachment)") { return "fileUpload" }
        if isText || matches(name, "(content|detail|description|remark|intro)") { return "textarea" }
        if javaType == "Date" { return "datetime" }
        if matches(name, "(type|status|sex|gender|state|level|flag)$") || name.hasPrefix("is_") { return "select" }
        return "input"
    }

    // 是否文本大字段
    static func isTextType(_ columnType: String) -> Bool { matches(columnType.lowercased(), "text|json|blob") }

    private static func matches(_ str: String, _ pattern: String) -> Bool {
        str.range(of: pattern, options: .regularExpression) != nil
    }
}
