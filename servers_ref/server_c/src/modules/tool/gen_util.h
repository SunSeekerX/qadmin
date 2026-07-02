// 代码生成纯函数工具：命名转换 + 类型映射 + 默认推断（不碰 DB/HTTP）
// 逐字对齐 NestJS server/src/modules/tool/gen_utils.ts
#ifndef QADMIN_GEN_UTIL_H
#define QADMIN_GEN_UTIL_H

#include <stdbool.h>

// 实体基类已提供的列（生成实体/DTO 时跳过），等价 BaseEntity / BASE_COLUMNS
bool gen_is_base_column(const char *column_name);

// snake_case → camelCase。写入 out（容量 out_size），返回 out
char *gen_to_camel_case(const char *str, char *out, int out_size);

// snake_case → PascalCase。写入 out，返回 out
char *gen_to_pascal_case(const char *str, char *out, int out_size);

// 导入表名时剥离前缀（sys_/biz_/infra_/gen_/t_）。写入 out，返回 out
char *gen_strip_table_prefix(const char *table_name, char *out, int out_size);

// MySQL 列类型 → RuoYi Java 类型（Long/Integer/BigDecimal/Double/Boolean/Date/String）
const char *gen_mysql_to_java_type(const char *column_type);

// Java 类型 → TypeScript 类型（number/boolean/Date/string）
const char *gen_java_to_ts_type(const char *java_type);

// 解析 varchar(64) → 64；无括号返回 0
int gen_parse_column_length(const char *column_type);

// 按列名 + Java 类型推断前端展示控件类型
// 返回常量串：imageUpload/fileUpload/textarea/datetime/select/input
const char *gen_infer_html_type(const char *column_name, const char *java_type, bool is_text);

// 是否文本大字段（text/json/blob，大小写不敏感）
bool gen_is_text_type(const char *column_type);

#endif
