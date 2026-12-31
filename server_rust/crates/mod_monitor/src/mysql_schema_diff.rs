use qadmin_core::error::{AppError, AppResult};
use qadmin_infra::app_state::AppState;
use sea_orm::{ConnectionTrait, DbBackend, Statement};
use serde_json::{Value, json};
use sha2::{Digest, Sha256};
use std::collections::{BTreeMap, BTreeSet};

fn text<'a>(v: &'a Value, key: &str) -> &'a str {
  v[key].as_str().unwrap_or("")
}
fn quote(s: &str) -> String {
  format!("`{}`", s.replace('`', "``"))
}
fn default_value(v: &Value) -> String {
  if v.is_null() {
    return "<NULL>".into();
  }
  let s = v
    .as_str()
    .map(str::to_owned)
    .unwrap_or_else(|| v.to_string());
  if s.eq_ignore_ascii_case("current_timestamp") || s.eq_ignore_ascii_case("current_timestamp()") {
    "CURRENT_TIMESTAMP".into()
  } else {
    s
  }
}
fn normalize_type(s: &str) -> String {
  let mut folded = String::new();
  let mut quote = None;
  let mut chars = s.trim().chars().peekable();
  while let Some(c) = chars.next() {
    if let Some(q) = quote {
      folded.push(c);
      if c == '\\' {
        if let Some(next) = chars.next() {
          folded.push(next);
        }
      } else if c == q {
        if chars.peek() == Some(&q) {
          folded.push(chars.next().unwrap());
        } else {
          quote = None;
        }
      }
    } else if c == '\'' || c == '"' || c == '`' {
      quote = Some(c);
      folded.push(c);
    } else {
      folded.push(c.to_ascii_lowercase());
    }
  }
  let mut s = folded;
  for name in ["tinyint", "smallint", "mediumint", "int", "bigint"] {
    let prefix = format!("{name}(");
    if s.starts_with(&prefix) {
      if let Some(end) = s.find(')') {
        if s[prefix.len()..end].chars().all(|c| c.is_ascii_digit()) {
          s = format!("{name}{}", &s[end + 1..]);
        }
      }
    }
  }
  for name in ["datetime", "timestamp", "time"] {
    s = s.replace(&format!("{name}(0)"), name);
  }
  s
}
fn normalize_extra(s: &str) -> String {
  s.replace("DEFAULT_GENERATED", "")
    .trim()
    .to_lowercase()
    .replace("current_timestamp()", "current_timestamp")
}
fn add(statements: &mut Vec<Value>, sql: String, category: &str) {
  statements.push(json!({"index":statements.len(),"sql":sql,"category":category}));
}

pub fn diff_schema(
  database: &str,
  baseline: &Value,
  tables: &[Value],
  columns: &[Value],
  indexes: &[Value],
) -> AppResult<Value> {
  let expected = baseline["tables"]
    .as_array()
    .ok_or_else(|| AppError::Internal("结构基线 tables 无效".into()))?;
  let at: BTreeMap<&str, &Value> = tables.iter().map(|t| (text(t, "tableName"), t)).collect();
  let mut ac: BTreeMap<&str, BTreeMap<&str, &Value>> = BTreeMap::new();
  let mut ai: BTreeMap<&str, BTreeMap<&str, Vec<&Value>>> = BTreeMap::new();
  for c in columns {
    ac.entry(text(c, "tableName"))
      .or_default()
      .insert(text(c, "columnName"), c);
  }
  for i in indexes {
    ai.entry(text(i, "tableName"))
      .or_default()
      .entry(text(i, "indexName"))
      .or_default()
      .push(i);
  }
  let expected_names: BTreeSet<&str> = expected.iter().map(|t| text(t, "name")).collect();
  let mut statements = Vec::new();
  for table in expected {
    let name = text(table, "name");
    let Some(actual) = at.get(name) else {
      add(&mut statements, text(table, "createSql").into(), "safe");
      continue;
    };
    let prefix = format!("ALTER TABLE {} ", quote(name));
    let table_cols = ac.get(name).cloned().unwrap_or_default();
    let table_indexes = ai.get(name).cloned().unwrap_or_default();
    let cols = table["columns"]
      .as_array()
      .ok_or_else(|| AppError::Internal("结构基线 columns 无效".into()))?;
    let column_names: BTreeSet<&str> = cols.iter().map(|c| text(c, "name")).collect();
    for col in cols {
      let Some(a) = table_cols.get(text(col, "name")) else {
        add(
          &mut statements,
          format!("{prefix}ADD COLUMN {}", text(col, "definition")),
          "safe",
        );
        continue;
      };
      if text(col, "type") != normalize_type(text(a, "columnType"))
        || col["nullable"].as_bool() != Some(text(a, "isNullable") == "YES")
        || default_value(&col["default"]) != default_value(&a["columnDefault"])
        || text(col, "comment") != text(a, "columnComment")
        || normalize_extra(text(col, "extra")) != normalize_extra(text(a, "extra"))
        || (!text(a, "collationName").is_empty()
          && !text(col, "collation").is_empty()
          && text(a, "collationName") != text(col, "collation"))
      {
        add(
          &mut statements,
          format!("{prefix}MODIFY COLUMN {}", text(col, "definition")),
          "dangerous",
        );
      }
    }
    for col in table_cols.keys().filter(|n| !column_names.contains(**n)) {
      add(
        &mut statements,
        format!("{prefix}DROP COLUMN {}", quote(col)),
        "dangerous",
      );
    }
    let indexes = table["indexes"]
      .as_array()
      .ok_or_else(|| AppError::Internal("结构基线 indexes 无效".into()))?;
    let names: BTreeSet<&str> = indexes.iter().map(|i| text(i, "name")).collect();
    let drop_index = |n: &str| {
      if n == "PRIMARY" {
        "DROP PRIMARY KEY".into()
      } else {
        format!("DROP INDEX {}", quote(n))
      }
    };
    for index in indexes {
      let n = text(index, "name");
      let parts = table_indexes.get(n).cloned().unwrap_or_default();
      let actual_signature = if parts.is_empty() {
        String::new()
      } else {
        let kind = if n == "PRIMARY" {
          "PRIMARY"
        } else if parts[0]["nonUnique"].as_u64() == Some(0) {
          "UNIQUE"
        } else {
          "INDEX"
        };
        let keys: Vec<String> = parts
          .iter()
          .map(|p| {
            format!(
              "{}{}{}",
              quote(text(p, "columnName")),
              if p["subPart"].is_null() {
                String::new()
              } else {
                format!("({})", p["subPart"])
              },
              if text(p, "collation") == "D" {
                " DESC"
              } else {
                ""
              }
            )
          })
          .collect();
        format!("{kind}({})", keys.join(","))
      };
      let attrs_differ = !parts.is_empty()
        && (!text(index, "type").eq_ignore_ascii_case(text(parts[0], "indexType"))
          || text(index, "comment") != text(parts[0], "indexComment")
          || index["visible"].as_bool() != Some(text(parts[0], "isVisible") != "NO"));
      if actual_signature != text(index, "signature") || attrs_differ {
        if !parts.is_empty() {
          add(
            &mut statements,
            format!("{prefix}{}", drop_index(n)),
            "dangerous",
          );
        }
        add(
          &mut statements,
          format!("{prefix}ADD {}", text(index, "definition")),
          "safe",
        );
      }
    }
    for n in table_indexes.keys().filter(|n| !names.contains(**n)) {
      add(
        &mut statements,
        format!("{prefix}{}", drop_index(n)),
        "dangerous",
      );
    }
    if !text(table, "engine").is_empty()
      && !text(table, "engine").eq_ignore_ascii_case(text(actual, "engine"))
    {
      add(
        &mut statements,
        format!("{prefix}ENGINE={}", text(table, "engine")),
        "dangerous",
      );
    }
    if !text(table, "collation").is_empty()
      && text(table, "collation") != text(actual, "tableCollation")
    {
      add(
        &mut statements,
        format!("{prefix}COLLATE={}", text(table, "collation")),
        "dangerous",
      );
    }
    if text(table, "comment") != text(actual, "tableComment") {
      add(
        &mut statements,
        format!(
          "{prefix}COMMENT='{}'",
          text(table, "comment")
            .replace('\\', "\\\\")
            .replace('\'', "''")
        ),
        "dangerous",
      );
    }
    if !text(table, "rowFormat").is_empty()
      && !text(table, "rowFormat").eq_ignore_ascii_case(text(actual, "rowFormat"))
    {
      add(
        &mut statements,
        format!("{prefix}ROW_FORMAT={}", text(table, "rowFormat")),
        "dangerous",
      );
    }
  }
  for name in at.keys().filter(|n| !expected_names.contains(**n)) {
    add(
      &mut statements,
      format!("DROP TABLE {}", quote(name)),
      "dangerous",
    );
  }
  Ok(
    json!({"database":database,"baseline":"init.sql","total":statements.len(),"dangerousCount":statements.iter().filter(|s|text(s,"category")=="dangerous").count(),"statements":statements}),
  )
}

async fn metadata(state: &AppState, sql: &str) -> AppResult<Vec<Value>> {
  let rows = state
    .db_admin
    .query_all_raw(Statement::from_string(DbBackend::MySql, sql))
    .await
    .map_err(|e| AppError::Database(e.to_string()))?;
  rows
    .iter()
    .map(|r| {
      r.try_get::<Value>("", "data")
        .map_err(|e| AppError::Database(e.to_string()))
    })
    .collect()
}

pub async fn schema_diff(state: &AppState) -> AppResult<Value> {
  let dir = std::path::Path::new("../server_data/shared/mysql");
  let source = tokio::fs::read(dir.join("init.sql"))
    .await
    .map_err(|e| AppError::Internal(e.to_string()))?;
  let projection = tokio::fs::read(dir.join("schema_baseline.json"))
    .await
    .map_err(|e| AppError::Internal(e.to_string()))?;
  let baseline: Value =
    serde_json::from_slice(&projection).map_err(|e| AppError::Internal(e.to_string()))?;
  let source = String::from_utf8(source)
    .map_err(|e| AppError::Internal(e.to_string()))?
    .replace("\r\n", "\n");
  if baseline["version"] != 1
    || text(&baseline, "sha256") != hex::encode(Sha256::digest(source.as_bytes()))
  {
    return Err(AppError::Internal(
      "init.sql 基线投影过期，请在 server_go 运行 go run ./cmd/schema_baseline".into(),
    ));
  }
  let tables = metadata(state,"SELECT JSON_OBJECT('tableName',TABLE_NAME,'engine',ENGINE,'tableCollation',TABLE_COLLATION,'tableComment',TABLE_COMMENT,'rowFormat',ROW_FORMAT) AS data FROM information_schema.TABLES WHERE TABLE_SCHEMA=DATABASE() AND TABLE_TYPE='BASE TABLE' ORDER BY TABLE_NAME").await?;
  let columns = metadata(state,"SELECT JSON_OBJECT('tableName',TABLE_NAME,'columnName',COLUMN_NAME,'columnType',COLUMN_TYPE,'isNullable',IS_NULLABLE,'columnDefault',COLUMN_DEFAULT,'columnComment',COLUMN_COMMENT,'extra',EXTRA,'collationName',IFNULL(COLLATION_NAME,'')) AS data FROM information_schema.COLUMNS WHERE TABLE_SCHEMA=DATABASE() ORDER BY TABLE_NAME,ORDINAL_POSITION").await?;
  let indexes = metadata(state,"SELECT JSON_OBJECT('tableName',TABLE_NAME,'indexName',INDEX_NAME,'nonUnique',NON_UNIQUE,'seqInIndex',SEQ_IN_INDEX,'columnName',IFNULL(COLUMN_NAME,''),'subPart',SUB_PART,'indexType',INDEX_TYPE,'indexComment',INDEX_COMMENT,'isVisible',IS_VISIBLE,'collation',IFNULL(COLLATION,'')) AS data FROM information_schema.STATISTICS WHERE TABLE_SCHEMA=DATABASE() ORDER BY TABLE_NAME,INDEX_NAME,SEQ_IN_INDEX").await?;
  let row = state
    .db_admin
    .query_one_raw(Statement::from_string(
      DbBackend::MySql,
      "SELECT DATABASE() AS name",
    ))
    .await
    .map_err(|e| AppError::Database(e.to_string()))?
    .ok_or_else(|| AppError::Internal("未选择数据库".into()))?;
  let database: String = row
    .try_get("", "name")
    .map_err(|e| AppError::Database(e.to_string()))?;
  diff_schema(&database, &baseline, &tables, &columns, &indexes)
}

#[cfg(test)]
mod tests {
  use super::*;
  #[test]
  fn shared_mysql_schema_contract() {
    let f: Value = serde_json::from_str(include_str!(
      "../../../../tests/fixtures/mysql_schema_diff.json"
    ))
    .unwrap();
    let baseline: Value = serde_json::from_str(include_str!(
      "../../../../tests/fixtures/mysql_schema_baseline.json"
    ))
    .unwrap();
    let result = diff_schema(
      text(&f, "database"),
      &baseline,
      f["tables"].as_array().unwrap(),
      f["columns"].as_array().unwrap(),
      f["indexes"].as_array().unwrap(),
    )
    .unwrap();
    assert_eq!(result, f["expected"]);
  }
}
