// 代码生成纯函数工具实现（gen_util.h 落地）
// 逐字对齐 NestJS gen_utils.ts：命名转换 / 类型映射 / 控件推断，不碰 DB/HTTP
#include "modules/tool/gen_util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// BASE_COLUMNS：实体基类列，生成时跳过
static const char *const BASE_COLUMNS[] = {
  "create_time", "update_time", "create_by", "update_by",
  "remark", "version", "del_flag", "tenant_id",
};

bool gen_is_base_column(const char *column_name) {
  if (!column_name) return false;
  for (size_t i = 0; i < sizeof(BASE_COLUMNS) / sizeof(BASE_COLUMNS[0]); i++) {
    if (strcmp(column_name, BASE_COLUMNS[i]) == 0) return true;
  }
  return false;
}

// 前缀剥离表（与 gen_utils.ts STRIP_PREFIXES 逐字一致，顺序敏感）
static const char *const STRIP_PREFIXES[] = { "sys_", "biz_", "infra_", "gen_", "t_" };

char *gen_strip_table_prefix(const char *table_name, char *out, int out_size) {
  const char *src = table_name ? table_name : "";
  for (size_t i = 0; i < sizeof(STRIP_PREFIXES) / sizeof(STRIP_PREFIXES[0]); i++) {
    size_t plen = strlen(STRIP_PREFIXES[i]);
    if (strncmp(src, STRIP_PREFIXES[i], plen) == 0) {
      src += plen;
      break;  // 只剥一次（对齐 JS for…return）
    }
  }
  snprintf(out, out_size, "%s", src);
  return out;
}

// snake_case → camelCase：_ 后字母/数字转大写，去掉下划线（对齐 /_([a-z0-9])/g → 大写）
char *gen_to_camel_case(const char *str, char *out, int out_size) {
  const char *s = str ? str : "";
  int o = 0;
  int up_next = 0;
  for (int i = 0; s[i] && o < out_size - 1; i++) {
    char c = s[i];
    if (c == '_') {
      char n = s[i + 1];
      // 仅当下一个是 a-z0-9 时把它转大写并跳过下划线
      if ((n >= 'a' && n <= 'z') || (n >= '0' && n <= '9')) {
        up_next = 1;
        continue;
      }
      out[o++] = c;  // 下划线后非小写/数字，保留下划线（与 JS 正则不匹配时一致）
      continue;
    }
    if (up_next) {
      out[o++] = (char)toupper((unsigned char)c);
      up_next = 0;
    } else {
      out[o++] = c;
    }
  }
  out[o] = '\0';
  return out;
}

char *gen_to_pascal_case(const char *str, char *out, int out_size) {
  gen_to_camel_case(str, out, out_size);
  if (out[0]) out[0] = (char)toupper((unsigned char)out[0]);
  return out;
}

// 列类型前缀小写匹配
static int starts_with_ci(const char *type_lc, const char *prefix) {
  return strncmp(type_lc, prefix, strlen(prefix)) == 0;
}

const char *gen_mysql_to_java_type(const char *column_type) {
  char t[64];
  int i = 0;
  for (; column_type && column_type[i] && i < (int)sizeof(t) - 1; i++) {
    t[i] = (char)tolower((unsigned char)column_type[i]);
  }
  t[i] = '\0';
  if (starts_with_ci(t, "bigint")) return "Long";
  if (starts_with_ci(t, "int") || starts_with_ci(t, "tinyint") || starts_with_ci(t, "smallint") || starts_with_ci(t, "mediumint")) return "Integer";
  if (starts_with_ci(t, "decimal") || starts_with_ci(t, "numeric")) return "BigDecimal";
  if (starts_with_ci(t, "float") || starts_with_ci(t, "double")) return "Double";
  if (starts_with_ci(t, "bit") || starts_with_ci(t, "bool")) return "Boolean";
  if (starts_with_ci(t, "date") || starts_with_ci(t, "time") || starts_with_ci(t, "timestamp") || starts_with_ci(t, "year")) return "Date";
  return "String";
}

const char *gen_java_to_ts_type(const char *java_type) {
  if (!java_type) return "string";
  if (strcmp(java_type, "Long") == 0 || strcmp(java_type, "Integer") == 0 ||
      strcmp(java_type, "Double") == 0 || strcmp(java_type, "BigDecimal") == 0) return "number";
  if (strcmp(java_type, "Boolean") == 0) return "boolean";
  if (strcmp(java_type, "Date") == 0) return "Date";
  return "string";
}

int gen_parse_column_length(const char *column_type) {
  if (!column_type) return 0;
  const char *lp = strchr(column_type, '(');
  if (!lp) return 0;
  return atoi(lp + 1);
}

// 子串大小写不敏感包含
static int contains_ci(const char *hay, const char *needle) {
  size_t nlen = strlen(needle);
  for (const char *p = hay; *p; p++) {
    if (strncasecmp(p, needle, nlen) == 0) return 1;
  }
  return 0;
}

const char *gen_infer_html_type(const char *column_name, const char *java_type, bool is_text) {
  const char *name = column_name ? column_name : "";
  if (contains_ci(name, "image") || contains_ci(name, "avatar") || contains_ci(name, "photo") ||
      contains_ci(name, "cover") || contains_ci(name, "icon")) return "imageUpload";
  if (contains_ci(name, "file") || contains_ci(name, "attachment")) return "fileUpload";
  if (is_text || contains_ci(name, "content") || contains_ci(name, "detail") ||
      contains_ci(name, "description") || contains_ci(name, "remark") || contains_ci(name, "intro")) return "textarea";
  if (java_type && strcmp(java_type, "Date") == 0) return "datetime";
  // 名称以 type/status/sex/gender/state/level/flag 结尾，或以 is_ 开头 → select
  size_t nlen = strlen(name);
  static const char *const suffixes[] = { "type", "status", "sex", "gender", "state", "level", "flag" };
  for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); i++) {
    size_t slen = strlen(suffixes[i]);
    if (nlen >= slen && strncasecmp(name + nlen - slen, suffixes[i], slen) == 0) return "select";
  }
  if (strncmp(name, "is_", 3) == 0) return "select";
  return "input";
}

bool gen_is_text_type(const char *column_type) {
  if (!column_type) return false;
  return contains_ci(column_type, "text") || contains_ci(column_type, "json") || contains_ci(column_type, "blob");
}
