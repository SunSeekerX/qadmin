// 代码生成纯函数工具：命名转换 + 类型映射 + 默认推断（不碰 DB/HTTP）
// 逐行对齐 NestJS server/src/modules/tool/gen/gen_utils.ts + server_php GenUtils.php

#pragma once

#include <algorithm>
#include <cctype>
#include <regex>
#include <set>
#include <string>
#include <vector>

namespace GenUtils {

// 实体基类已提供的列（生成实体/DTO 时跳过），等价 BaseEntity
inline const std::set<std::string>& baseColumns() {
  static const std::set<std::string> kCols = {"create_time", "update_time", "create_by", "update_by",
                                              "remark",      "version",     "del_flag",  "tenant_id"};
  return kCols;
}

inline bool isBaseColumn(const std::string& columnName) { return baseColumns().count(columnName) > 0; }

// 导入表名时尝试剥离的前缀（顺序敏感，先匹配先用）
inline std::string stripTablePrefix(const std::string& tableName) {
  static const std::vector<std::string> kPrefixes = {"sys_", "biz_", "infra_", "gen_", "t_"};
  for (const auto& prefix : kPrefixes) {
    if (tableName.size() >= prefix.size() && tableName.compare(0, prefix.size(), prefix) == 0) {
      return tableName.substr(prefix.size());
    }
  }
  return tableName;
}

// snake_case → camelCase（仅大写 _ 后的小写/数字，对齐 JS /_([a-z0-9])/g）
inline std::string toCamelCase(const std::string& str) {
  std::string out;
  for (size_t i = 0; i < str.size(); ++i) {
    char c = str[i];
    if (c == '_' && i + 1 < str.size() && ((str[i + 1] >= 'a' && str[i + 1] <= 'z') || (str[i + 1] >= '0' && str[i + 1] <= '9'))) {
      out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(str[i + 1]))));
      ++i;
    } else {
      out.push_back(c);
    }
  }
  return out;
}

// snake_case → PascalCase
inline std::string toPascalCase(const std::string& str) {
  std::string camel = toCamelCase(str);
  if (camel.empty()) return camel;
  camel[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(camel[0])));
  return camel;
}

inline std::string lower(const std::string& s) {
  std::string out = s;
  std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return std::tolower(c); });
  return out;
}

inline bool startsWith(const std::string& s, const std::string& p) {
  return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}

// MySQL 列类型 → RuoYi Java 类型（前端字段编辑下拉用的就是这套值）
inline std::string mysqlToJavaType(const std::string& columnType) {
  std::string type = lower(columnType);
  if (startsWith(type, "bigint")) return "Long";
  if (startsWith(type, "int") || startsWith(type, "tinyint") || startsWith(type, "smallint") || startsWith(type, "mediumint")) return "Integer";
  if (startsWith(type, "decimal") || startsWith(type, "numeric")) return "BigDecimal";
  if (startsWith(type, "float") || startsWith(type, "double")) return "Double";
  if (startsWith(type, "bit") || startsWith(type, "bool")) return "Boolean";
  if (startsWith(type, "date") || startsWith(type, "time") || startsWith(type, "timestamp") || startsWith(type, "year")) return "Date";
  return "String";
}

// Java 类型 → TypeScript 类型
inline std::string javaToTsType(const std::string& javaType) {
  if (javaType == "Long" || javaType == "Integer" || javaType == "Double" || javaType == "BigDecimal") return "number";
  if (javaType == "Boolean") return "boolean";
  if (javaType == "Date") return "Date";
  return "string";
}

// 解析 varchar(64) → 64，无则 -1
inline int parseColumnLength(const std::string& columnType) {
  std::smatch m;
  static const std::regex re("\\((\\d+)\\)");
  if (!std::regex_search(columnType, m, re)) return -1;
  try {
    return std::stoi(m[1].str());
  } catch (...) {
    return -1;
  }
}

// 是否文本大字段
inline bool isTextType(const std::string& columnType) {
  static const std::regex re("text|json|blob", std::regex::icase);
  return std::regex_search(columnType, re);
}

// 按列名 + Java 类型推断前端展示控件类型
inline std::string inferHtmlType(const std::string& columnName, const std::string& javaType, bool isText) {
  std::string name = lower(columnName);
  if (std::regex_search(name, std::regex("(image|avatar|photo|cover|icon)"))) return "imageUpload";
  if (std::regex_search(name, std::regex("(file|attachment)"))) return "fileUpload";
  if (isText || std::regex_search(name, std::regex("(content|detail|description|remark|intro)"))) return "textarea";
  if (javaType == "Date") return "datetime";
  if (std::regex_search(name, std::regex("(type|status|sex|gender|state|level|flag)$")) || startsWith(name, "is_")) return "select";
  return "input";
}

}  // namespace GenUtils
