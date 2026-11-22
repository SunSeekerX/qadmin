// 代码生成纯函数工具：命名转换 + 类型映射 + 默认推断。对齐 NestJS gen_utils.ts
use std::sync::LazyLock;

use regex::Regex;

// 实体基类已提供的列（生成时跳过），等价 BaseEntity
pub fn is_base_column(name: &str) -> bool {
  matches!(
    name,
    "create_time" | "update_time" | "create_by" | "update_by" | "remark" | "version" | "del_flag" | "tenant_id"
  )
}

const STRIP_PREFIXES: [&str; 5] = ["sys_", "biz_", "infra_", "gen_", "t_"];

pub fn strip_table_prefix(table_name: &str) -> String {
  for p in STRIP_PREFIXES {
    if let Some(rest) = table_name.strip_prefix(p) {
      return rest.to_string();
    }
  }
  table_name.to_string()
}

static CAMEL_RE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"_([a-z0-9])").unwrap());

// snake_case → camelCase
pub fn to_camel_case(s: &str) -> String {
  CAMEL_RE
    .replace_all(s, |caps: &regex::Captures| caps[1].to_uppercase())
    .into_owned()
}

// snake_case → PascalCase
pub fn to_pascal_case(s: &str) -> String {
  let camel = to_camel_case(s);
  let mut chars = camel.chars();
  match chars.next() {
    Some(first) => first.to_uppercase().collect::<String>() + chars.as_str(),
    None => camel,
  }
}

// MySQL 列类型 → 类型标识（前端字段编辑下拉用）
pub fn mysql_to_java_type(column_type: &str) -> &'static str {
  let t = column_type.to_lowercase();
  if t.starts_with("bigint") {
    "Long"
  } else if t.starts_with("int") || t.starts_with("tinyint") || t.starts_with("smallint") || t.starts_with("mediumint") {
    "Integer"
  } else if t.starts_with("decimal") || t.starts_with("numeric") {
    "BigDecimal"
  } else if t.starts_with("float") || t.starts_with("double") {
    "Double"
  } else if t.starts_with("bit") || t.starts_with("bool") {
    "Boolean"
  } else if t.starts_with("date") || t.starts_with("time") || t.starts_with("timestamp") || t.starts_with("year") {
    "Date"
  } else {
    "String"
  }
}

// 类型标识 → Rust 类型
pub fn java_to_rust_type(java_type: &str) -> &'static str {
  match java_type {
    "Long" => "i64",
    "Integer" => "i32",
    "Double" | "BigDecimal" => "f64",
    "Boolean" => "bool",
    "Date" => "DateTime",
    _ => "String",
  }
}

// 类型标识 → TypeScript 类型
pub fn java_to_ts_type(java_type: &str) -> &'static str {
  match java_type {
    "Long" | "Integer" | "Double" | "BigDecimal" => "number",
    "Boolean" => "boolean",
    "Date" => "Date",
    _ => "string",
  }
}

static IMAGE_RE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"(image|avatar|photo|cover|icon)").unwrap());
static FILE_RE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"(file|attachment)").unwrap());
static TEXT_NAME_RE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"(content|detail|description|remark|intro)").unwrap());
static SEL_RE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"(type|status|sex|gender|state|level|flag)$").unwrap());
static TEXT_TY_RE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"(?i)text|json|blob").unwrap());

// 按列名 + 类型推断前端控件类型
pub fn infer_html_type(column_name: &str, java_type: &str, is_text: bool) -> &'static str {
  let name = column_name.to_lowercase();
  if IMAGE_RE.is_match(&name) {
    "imageUpload"
  } else if FILE_RE.is_match(&name) {
    "fileUpload"
  } else if is_text || TEXT_NAME_RE.is_match(&name) {
    "textarea"
  } else if java_type == "Date" {
    "datetime"
  } else if SEL_RE.is_match(&name) || name.starts_with("is_") {
    "select"
  } else {
    "input"
  }
}

pub fn is_text_type(column_type: &str) -> bool {
  TEXT_TY_RE.is_match(column_type)
}
