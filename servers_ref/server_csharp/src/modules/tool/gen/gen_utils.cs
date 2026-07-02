using System.Text.RegularExpressions;

namespace QAdmin.Modules.Tool;

// 代码生成纯函数工具：命名转换 + 类型映射 + 默认推断（不碰 DB/HTTP）。逐字对齐 NestJS gen_utils.ts
public static class GenUtils
{
    // 实体基类已提供的列（生成实体/DTO 时跳过），等价 BaseEntity
    public static readonly HashSet<string> BaseColumns = new()
    {
        "create_time", "update_time", "create_by", "update_by", "remark", "version", "del_flag", "tenant_id",
    };

    // 导入表名时尝试剥离的前缀
    private static readonly string[] StripPrefixes = { "sys_", "biz_", "infra_", "gen_", "t_" };

    public static string StripTablePrefix(string tableName)
    {
        foreach (var prefix in StripPrefixes)
            if (tableName.StartsWith(prefix)) return tableName[prefix.Length..];
        return tableName;
    }

    // snake_case → camelCase
    public static string ToCamelCase(string str) =>
        Regex.Replace(str, "_([a-z0-9])", m => m.Groups[1].Value.ToUpperInvariant());

    // snake_case → PascalCase
    public static string ToPascalCase(string str)
    {
        var camel = ToCamelCase(str);
        return camel.Length == 0 ? camel : char.ToUpperInvariant(camel[0]) + camel[1..];
    }

    // MySQL 列类型 → RuoYi Java 类型（前端字段编辑下拉用的就是这套值）
    public static string MysqlToJavaType(string columnType)
    {
        var type = (columnType ?? "").ToLowerInvariant();
        if (type.StartsWith("bigint")) return "Long";
        if (type.StartsWith("int") || type.StartsWith("tinyint") || type.StartsWith("smallint") || type.StartsWith("mediumint")) return "Integer";
        if (type.StartsWith("decimal") || type.StartsWith("numeric")) return "BigDecimal";
        if (type.StartsWith("float") || type.StartsWith("double")) return "Double";
        if (type.StartsWith("bit") || type.StartsWith("bool")) return "Boolean";
        if (type.StartsWith("date") || type.StartsWith("time") || type.StartsWith("timestamp") || type.StartsWith("year")) return "Date";
        return "String";
    }

    // Java 类型 → TypeScript 类型
    public static string JavaToTsType(string? javaType)
    {
        if (javaType is "Long" or "Integer" or "Double" or "BigDecimal") return "number";
        if (javaType == "Boolean") return "boolean";
        if (javaType == "Date") return "Date";
        return "string";
    }

    // 解析 varchar(64) → 64
    public static int? ParseColumnLength(string? columnType)
    {
        var match = Regex.Match(columnType ?? "", @"\((\d+)\)");
        if (!match.Success) return null;
        return int.TryParse(match.Groups[1].Value, out var value) ? value : null;
    }

    // 按列名 + Java 类型推断前端展示控件类型
    public static string InferHtmlType(string columnName, string javaType, bool isText)
    {
        var name = (columnName ?? "").ToLowerInvariant();
        if (Regex.IsMatch(name, "(image|avatar|photo|cover|icon)")) return "imageUpload";
        if (Regex.IsMatch(name, "(file|attachment)")) return "fileUpload";
        if (isText || Regex.IsMatch(name, "(content|detail|description|remark|intro)")) return "textarea";
        if (javaType == "Date") return "datetime";
        if (Regex.IsMatch(name, "(type|status|sex|gender|state|level|flag)$") || name.StartsWith("is_")) return "select";
        return "input";
    }

    // 是否文本大字段
    public static bool IsTextType(string? columnType) =>
        Regex.IsMatch(columnType ?? "", "text|json|blob", RegexOptions.IgnoreCase);
}
