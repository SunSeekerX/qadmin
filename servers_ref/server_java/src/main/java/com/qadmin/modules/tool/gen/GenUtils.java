package com.qadmin.modules.tool.gen;

import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

// 代码生成纯函数工具：命名转换 + 类型映射 + 默认推断（不碰 DB/HTTP），对齐 NestJS gen_utils.ts
public final class GenUtils {

  private GenUtils() {}

  // 实体基类已提供的列（生成实体/DTO 时跳过），等价 BaseEntity
  public static final Set<String> BASE_COLUMNS = Set.of(
      "create_time", "update_time", "create_by", "update_by", "remark", "version", "del_flag", "tenant_id");

  // 导入表名时尝试剥离的前缀
  private static final String[] STRIP_PREFIXES = {"sys_", "biz_", "infra_", "gen_", "t_"};

  // 解析 varchar(64) → 64
  private static final Pattern LENGTH_REGEX = Pattern.compile("\\((\\d+)\\)");

  // snake_case → camelCase
  private static final Pattern CAMEL_REGEX = Pattern.compile("_([a-z0-9])");

  // 剥离表前缀
  public static String stripTablePrefix(String tableName) {
    for (String prefix : STRIP_PREFIXES) {
      if (tableName.startsWith(prefix)) return tableName.substring(prefix.length());
    }
    return tableName;
  }

  // snake_case → camelCase
  public static String toCamelCase(String str) {
    Matcher m = CAMEL_REGEX.matcher(str);
    StringBuilder sb = new StringBuilder();
    while (m.find()) m.appendReplacement(sb, m.group(1).toUpperCase());
    m.appendTail(sb);
    return sb.toString();
  }

  // snake_case → PascalCase
  public static String toPascalCase(String str) {
    String camel = toCamelCase(str);
    if (camel.isEmpty()) return camel;
    return Character.toUpperCase(camel.charAt(0)) + camel.substring(1);
  }

  // MySQL 列类型 → Java 类型（前端字段编辑下拉用的就是这套值）
  public static String mysqlToJavaType(String columnType) {
    String type = columnType.toLowerCase();
    if (type.startsWith("bigint")) return "Long";
    if (type.startsWith("int") || type.startsWith("tinyint") || type.startsWith("smallint") || type.startsWith("mediumint")) return "Integer";
    if (type.startsWith("decimal") || type.startsWith("numeric")) return "BigDecimal";
    if (type.startsWith("float") || type.startsWith("double")) return "Double";
    if (type.startsWith("bit") || type.startsWith("bool")) return "Boolean";
    if (type.startsWith("date") || type.startsWith("time") || type.startsWith("timestamp") || type.startsWith("year")) return "Date";
    return "String";
  }

  // Java 类型 → 生成实体用的 Java 类型（Date → LocalDateTime，其余原样）
  public static String javaToEntityType(String javaType) {
    if ("Date".equals(javaType)) return "LocalDateTime";
    return javaType;
  }

  // Java 类型 → TypeScript 类型
  public static String javaToTsType(String javaType) {
    if ("Long".equals(javaType) || "Integer".equals(javaType) || "Double".equals(javaType) || "BigDecimal".equals(javaType)) return "number";
    if ("Boolean".equals(javaType)) return "boolean";
    if ("Date".equals(javaType)) return "Date";
    return "string";
  }

  // 解析 varchar(64) → 64，无长度返回 0
  public static int parseColumnLength(String columnType) {
    Matcher m = LENGTH_REGEX.matcher(columnType);
    if (!m.find()) return 0;
    try {
      return Integer.parseInt(m.group(1));
    } catch (NumberFormatException e) {
      return 0;
    }
  }

  // 按列名 + Java 类型推断前端展示控件类型
  public static String inferHtmlType(String columnName, String javaType, boolean isText) {
    String name = columnName.toLowerCase();
    if (Pattern.compile("(image|avatar|photo|cover|icon)").matcher(name).find()) return "imageUpload";
    if (Pattern.compile("(file|attachment)").matcher(name).find()) return "fileUpload";
    if (isText || Pattern.compile("(content|detail|description|remark|intro)").matcher(name).find()) return "textarea";
    if ("Date".equals(javaType)) return "datetime";
    if (Pattern.compile("(type|status|sex|gender|state|level|flag)$").matcher(name).find() || name.startsWith("is_")) return "select";
    return "input";
  }

  // 是否文本大字段
  public static boolean isTextType(String columnType) {
    return Pattern.compile("text|json|blob", Pattern.CASE_INSENSITIVE).matcher(columnType).find();
  }
}
