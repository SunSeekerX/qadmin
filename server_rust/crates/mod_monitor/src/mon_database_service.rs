use sea_orm::*;

use qadmin_core::error::{AppError, AppResult};
use qadmin_infra::app_state::AppState;

use crate::monitor_dto::TableDataQuery;

// 防 SQL 注入：标识符只允许字母数字和下划线
fn is_valid_identifier(name: &str) -> bool {
  !name.is_empty() && name.chars().all(|c| c.is_ascii_alphanumeric() || c == '_')
}

// 查 information_schema 验证表是否存在
async fn validate_table_name(db: &DatabaseConnection, name: &str) -> AppResult<String> {
  if !is_valid_identifier(name) {
    return Err(AppError::BadRequest("非法表名：只允许字母、数字和下划线".into()));
  }
  let sql = "SELECT TABLE_NAME FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ?";
  let row = db
    .query_one_raw(Statement::from_sql_and_values(DbBackend::MySql, sql, [name.into()]))
    .await
    .map_err(|e| AppError::Database(e.to_string()))?;
  row
    .and_then(|r| r.try_get::<String>("", "TABLE_NAME").ok())
    .ok_or_else(|| AppError::BadRequest("表不存在".into()))
}

// 查 information_schema 验证列是否存在
async fn validate_column_name(db: &DatabaseConnection, table: &str, col: &str) -> AppResult<String> {
  if !is_valid_identifier(col) {
    return Err(AppError::BadRequest("非法列名：只允许字母、数字和下划线".into()));
  }
  let sql = "SELECT COLUMN_NAME FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? AND COLUMN_NAME = ?";
  let row = db
    .query_one_raw(Statement::from_sql_and_values(DbBackend::MySql, sql, [table.into(), col.into()]))
    .await
    .map_err(|e| AppError::Database(e.to_string()))?;
  row
    .and_then(|r| r.try_get::<String>("", "COLUMN_NAME").ok())
    .ok_or_else(|| AppError::BadRequest("列不存在".into()))
}

// 获取主键列（用于稳定排序兜底）
async fn get_primary_key_columns(db: &DatabaseConnection, table: &str) -> AppResult<Vec<String>> {
  let sql = "SELECT COLUMN_NAME FROM information_schema.KEY_COLUMN_USAGE \
    WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? AND CONSTRAINT_NAME = 'PRIMARY' \
    ORDER BY ORDINAL_POSITION";
  let rows = db
    .query_all_raw(Statement::from_sql_and_values(DbBackend::MySql, sql, [table.into()]))
    .await
    .map_err(|e| AppError::Database(e.to_string()))?;
  Ok(rows.iter().filter_map(|r| r.try_get::<String>("", "COLUMN_NAME").ok()).collect())
}

pub struct DatabaseService;

impl DatabaseService {
  // 获取所有表信息
  pub async fn get_tables(state: &AppState) -> AppResult<Vec<serde_json::Value>> {
    let sql = "SELECT \
      TABLE_NAME as tableName, \
      AUTO_INCREMENT as autoIncrement, \
      UPDATE_TIME as updateTime, \
      DATA_LENGTH as dataLength, \
      INDEX_LENGTH as indexLength, \
      ENGINE as engine, \
      TABLE_ROWS as tableRows, \
      TABLE_COMMENT as tableComment, \
      CREATE_TIME as createTime \
      FROM information_schema.TABLES \
      WHERE TABLE_SCHEMA = DATABASE() \
      ORDER BY TABLE_NAME";
    let rows = state
      .db_admin
      .query_all_raw(Statement::from_string(DbBackend::MySql, sql))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;

    let tables: Vec<serde_json::Value> = rows
      .iter()
      .map(|row| {
        serde_json::json!({
          "tableName": row.try_get::<String>("", "tableName").unwrap_or_default(),
          "autoIncrement": row.try_get::<Option<i64>>("", "autoIncrement").unwrap_or(None),
          "updateTime": row.try_get::<Option<String>>("", "updateTime").unwrap_or(None),
          "dataLength": row.try_get::<Option<i64>>("", "dataLength").unwrap_or(None),
          "indexLength": row.try_get::<Option<i64>>("", "indexLength").unwrap_or(None),
          "engine": row.try_get::<Option<String>>("", "engine").unwrap_or(None),
          "tableRows": row.try_get::<i64>("", "tableRows").unwrap_or(0),
          "tableComment": row.try_get::<String>("", "tableComment").unwrap_or_default(),
          "createTime": row.try_get::<Option<String>>("", "createTime").unwrap_or(None),
        })
      })
      .collect();
    Ok(tables)
  }

  // 获取数据库总大小
  pub async fn get_database_size(state: &AppState) -> AppResult<serde_json::Value> {
    let row = state
      .db_admin
      .query_one_raw(Statement::from_string(
        DbBackend::MySql,
        "SELECT SUM(data_length + index_length) AS size FROM information_schema.TABLES WHERE table_schema = DATABASE()",
      ))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;

    let size = row
      .and_then(|r| r.try_get::<Option<i64>>("", "size").ok().flatten())
      .unwrap_or(0);

    Ok(serde_json::json!({ "size": size }))
  }

  // 获取表的列信息
  pub async fn get_columns(
    state: &AppState,
    table_name: &str,
  ) -> AppResult<Vec<serde_json::Value>> {
    let safe = validate_table_name(&state.db_admin, table_name).await?;
    let sql = format!(
      "SELECT \
        COLUMN_NAME as columnName, \
        COLUMN_TYPE as columnType, \
        IS_NULLABLE as isNullable, \
        COLUMN_DEFAULT as columnDefault, \
        COLUMN_COMMENT as columnComment, \
        COLUMN_KEY as columnKey, \
        EXTRA as extra, \
        ORDINAL_POSITION as ordinalPosition \
      FROM information_schema.COLUMNS \
      WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = '{}' \
      ORDER BY ORDINAL_POSITION",
      safe
    );
    let rows = state
      .db_admin
      .query_all_raw(Statement::from_string(DbBackend::MySql, sql))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;

    let result: Vec<serde_json::Value> = rows
      .iter()
      .map(|row| {
        serde_json::json!({
          "columnName": row.try_get::<String>("", "columnName").unwrap_or_default(),
          "columnType": row.try_get::<String>("", "columnType").unwrap_or_default(),
          "isNullable": row.try_get::<String>("", "isNullable").unwrap_or_default(),
          "columnDefault": row.try_get::<Option<String>>("", "columnDefault").unwrap_or(None),
          "columnComment": row.try_get::<String>("", "columnComment").unwrap_or_default(),
          "columnKey": row.try_get::<String>("", "columnKey").unwrap_or_default(),
          "extra": row.try_get::<String>("", "extra").unwrap_or_default(),
          "ordinalPosition": row.try_get::<i32>("", "ordinalPosition").unwrap_or(0),
        })
      })
      .collect();
    Ok(result)
  }

  // 获取表的索引信息
  pub async fn get_indexes(
    state: &AppState,
    table_name: &str,
  ) -> AppResult<Vec<serde_json::Value>> {
    let safe = validate_table_name(&state.db_admin, table_name).await?;
    let sql = format!("SHOW INDEX FROM `{}`", safe);
    let rows = state
      .db_admin
      .query_all_raw(Statement::from_string(DbBackend::MySql, sql))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;

    let result: Vec<serde_json::Value> = rows
      .iter()
      .map(|row| {
        serde_json::json!({
          "Table": row.try_get::<String>("", "Table").unwrap_or_default(),
          "Non_unique": row.try_get::<i32>("", "Non_unique").unwrap_or(0),
          "Key_name": row.try_get::<String>("", "Key_name").unwrap_or_default(),
          "Seq_in_index": row.try_get::<i32>("", "Seq_in_index").unwrap_or(0),
          "Column_name": row.try_get::<String>("", "Column_name").unwrap_or_default(),
          "Collation": row.try_get::<Option<String>>("", "Collation").unwrap_or(None),
          "Cardinality": row.try_get::<Option<i64>>("", "Cardinality").unwrap_or(None),
          "Sub_part": row.try_get::<Option<i32>>("", "Sub_part").unwrap_or(None),
          "Null": row.try_get::<String>("", "Null").unwrap_or_default(),
          "Index_type": row.try_get::<String>("", "Index_type").unwrap_or_default(),
          "Comment": row.try_get::<String>("", "Comment").unwrap_or_default(),
        })
      })
      .collect();
    Ok(result)
  }

  // 获取表数据（分页 + 排序）
  pub async fn get_table_data(
    state: &AppState,
    table_name: &str,
    query: &TableDataQuery,
  ) -> AppResult<serde_json::Value> {
    let safe = validate_table_name(&state.db_admin, table_name).await?;

    // 构建 WHERE 子句（参数化）
    let mut where_clause = String::new();
    let mut filter_params: Vec<sea_orm::Value> = vec![];
    if let (Some(col), Some(val)) = (&query.filter_column, &query.filter_value) {
      let safe_col = validate_column_name(&state.db_admin, &safe, col).await?;
      let mode = query.filter_mode.as_deref().unwrap_or("like");
      if mode == "exact" {
        where_clause = format!("WHERE `{}` = ?", safe_col);
        filter_params.push(val.clone().into());
      } else {
        where_clause = format!("WHERE `{}` LIKE ?", safe_col);
        filter_params.push(format!("%{val}%").into());
      }
    }

    // 构建 ORDER BY 子句
    let pk_cols = get_primary_key_columns(&state.db_admin, &safe).await?;
    let order_clause = if let Some(ref order_col) = query.pagination.order_by_column {
      let safe_order_col = validate_column_name(&state.db_admin, &safe, order_col).await?;
      let direction = if query.pagination.is_asc.as_deref() == Some("descending") { "DESC" } else { "ASC" };
      let mut parts = vec![format!("`{}` {}", safe_order_col, direction)];
      for pk in &pk_cols {
        if pk != &safe_order_col {
          parts.push(format!("`{}` {}", pk, direction));
        }
      }
      format!("ORDER BY {}", parts.join(", "))
    } else if !pk_cols.is_empty() {
      let parts: Vec<String> = pk_cols.iter().map(|pk| format!("`{}` ASC", pk)).collect();
      format!("ORDER BY {}", parts.join(", "))
    } else {
      String::new()
    };

    // COUNT
    let count_sql = format!("SELECT COUNT(*) as total FROM `{}` {}", safe, where_clause);
    let count_row = state
      .db_admin
      .query_one_raw(Statement::from_sql_and_values(DbBackend::MySql, &count_sql, filter_params.clone()))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;
    let total = count_row
      .and_then(|r| r.try_get::<i64>("", "total").ok())
      .unwrap_or(0);

    // DATA
    let limit = std::cmp::min(query.pagination.limit(), 1000);
    let offset = query.pagination.offset();
    let data_sql = format!(
      "SELECT * FROM `{}` {} {} LIMIT {} OFFSET {}",
      safe, where_clause, order_clause, limit, offset
    );
    let rows = state
      .db_admin
      .query_all_raw(Statement::from_sql_and_values(DbBackend::MySql, &data_sql, filter_params))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;

    // 获取列名
    let col_sql = format!(
      "SELECT COLUMN_NAME FROM information_schema.COLUMNS \
      WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = '{}' \
      ORDER BY ORDINAL_POSITION",
      safe
    );
    let col_rows = state
      .db_admin
      .query_all_raw(Statement::from_string(DbBackend::MySql, col_sql))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;
    let columns: Vec<String> = col_rows
      .iter()
      .filter_map(|r| r.try_get::<String>("", "COLUMN_NAME").ok())
      .collect();

    // 把每行转为 JSON object
    let data_rows: Vec<serde_json::Value> = rows
      .iter()
      .map(|row| {
        let mut obj = serde_json::Map::new();
        for col in &columns {
          let val = row
            .try_get::<Option<String>>("", col.as_str())
            .unwrap_or(None);
          obj.insert(
            col.clone(),
            match val {
              Some(v) => serde_json::Value::String(v),
              None => serde_json::Value::Null,
            },
          );
        }
        serde_json::Value::Object(obj)
      })
      .collect();

    Ok(serde_json::json!({
      "rows": data_rows,
      "total": total,
      "columns": columns,
    }))
  }

  // 获取建表语句
  pub async fn get_create_sql(state: &AppState, table_name: &str) -> AppResult<serde_json::Value> {
    let safe = validate_table_name(&state.db_admin, table_name).await?;
    let sql = format!("SHOW CREATE TABLE `{}`", safe);
    let row = state
      .db_admin
      .query_one_raw(Statement::from_string(DbBackend::MySql, sql))
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;

    let create_sql = row
      .and_then(|r| r.try_get::<String>("", "Create Table").ok())
      .unwrap_or_default();

    Ok(serde_json::json!({
      "tableName": safe,
      "createSql": create_sql,
    }))
  }
}
