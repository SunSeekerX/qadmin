use std::collections::HashSet;
use std::path::{Path, PathBuf};

use sea_orm::*;

use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;

use crate::entities::{gen_table, gen_table_column};
use crate::gen_templates;
use crate::gen_utils as gu;

pub struct GenService;

// information_schema 表行
#[derive(Debug, Clone, FromQueryResult, serde::Serialize)]
#[serde(rename_all = "camelCase")]
pub struct DbTableRow {
  pub table_name: String,
  pub table_comment: String,
}

// information_schema 列行
#[derive(Debug, FromQueryResult)]
struct DbColumnRow {
  column_name: String,
  column_comment: String,
  column_type: String,
  is_nullable: String,
  column_key: String,
  extra: String,
}

impl GenService {
  fn db_name(state: &AppState) -> String {
    state.config.db.database.clone()
  }

  // 已导入生成表分页
  pub async fn list(
    state: &AppState,
    table_name: Option<&str>,
    table_comment: Option<&str>,
    offset: u64,
    limit: u64,
  ) -> AppResult<(Vec<gen_table::Model>, u64)> {
    let mut q = gen_table::Entity::find();
    if let Some(n) = table_name.filter(|s| !s.is_empty()) {
      q = q.filter(gen_table::Column::TableName.contains(n));
    }
    if let Some(c) = table_comment.filter(|s| !s.is_empty()) {
      q = q.filter(gen_table::Column::TableComment.contains(c));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q
      .order_by_desc(gen_table::Column::TableId)
      .offset(Some(offset))
      .limit(Some(limit))
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok((rows, total))
  }

  // DB 中尚未导入的表（information_schema，手动分页）
  pub async fn list_db_tables(
    state: &AppState,
    table_name: Option<&str>,
    table_comment: Option<&str>,
    offset: u64,
    limit: u64,
  ) -> AppResult<(Vec<DbTableRow>, u64)> {
    let backend = state.db_admin.get_database_backend();
    let mut sql = String::from(
      "SELECT table_name AS table_name, table_comment AS table_comment FROM information_schema.tables \
       WHERE table_schema = ? AND table_name NOT IN ('gen_table', 'gen_table_column') \
       AND table_name NOT IN (SELECT table_name FROM gen_table)",
    );
    let mut params: Vec<Value> = vec![Self::db_name(state).into()];
    if let Some(n) = table_name.filter(|s| !s.is_empty()) {
      sql.push_str(" AND table_name LIKE ?");
      params.push(format!("%{}%", n).into());
    }
    if let Some(c) = table_comment.filter(|s| !s.is_empty()) {
      sql.push_str(" AND table_comment LIKE ?");
      params.push(format!("%{}%", c).into());
    }
    sql.push_str(" ORDER BY create_time DESC");
    let all = DbTableRow::find_by_statement(Statement::from_sql_and_values(backend, &sql, params))
      .all(&state.db_admin)
      .await
      .db_err()?;
    let total = all.len() as u64;
    let start = (offset as usize).min(all.len());
    let end = (start + limit as usize).min(all.len());
    Ok((all[start..end].to_vec(), total))
  }

  // 表 + 字段详情
  pub async fn get_info(state: &AppState, table_id: i64) -> AppResult<(gen_table::Model, Vec<gen_table_column::Model>)> {
    let table = gen_table::Entity::find_by_id(table_id)
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest("生成配置不存在".into()))?;
    let cols = gen_table_column::Entity::find()
      .filter(gen_table_column::Column::TableId.eq(table_id))
      .order_by_asc(gen_table_column::Column::Sort)
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok((table, cols))
  }

  async fn read_db_columns(state: &AppState, table_name: &str) -> AppResult<Vec<DbColumnRow>> {
    let backend = state.db_admin.get_database_backend();
    let sql = "SELECT column_name AS column_name, column_comment AS column_comment, column_type AS column_type, \
               is_nullable AS is_nullable, column_key AS column_key, extra AS extra \
               FROM information_schema.columns WHERE table_schema = ? AND table_name = ? ORDER BY ordinal_position";
    DbColumnRow::find_by_statement(Statement::from_sql_and_values(
      backend,
      sql,
      [Self::db_name(state).into(), table_name.into()],
    ))
    .all(&state.db_admin)
    .await
    .db_err()
  }

  // DB 列 → gen_table_column ActiveModel（含默认勾选/类型推断）
  fn build_column(table_id: i64, col: &DbColumnRow, sort: i32) -> gen_table_column::ActiveModel {
    let java_type = gu::mysql_to_java_type(&col.column_type);
    let is_pk = if col.column_key == "PRI" { "1" } else { "0" };
    let is_base = gu::is_base_column(&col.column_name);
    let is_increment = if col.extra.to_lowercase().contains("auto_increment") { "1" } else { "0" };
    let is_required = if col.is_nullable == "NO" && is_pk != "1" && !is_base { "1" } else { "0" };
    let is_insert = if is_pk == "1" { "0" } else { "1" };
    let is_edit = if is_pk == "1" || is_base { "0" } else { "1" };
    let is_list = if is_base { "0" } else { "1" };
    let now = time_utils::now_utc();
    gen_table_column::ActiveModel {
      table_id: Set(table_id),
      column_name: Set(col.column_name.clone()),
      column_comment: Set(col.column_comment.clone()),
      column_type: Set(col.column_type.clone()),
      java_type: Set(java_type.to_string()),
      java_field: Set(gu::to_camel_case(&col.column_name)),
      is_pk: Set(is_pk.into()),
      is_increment: Set(is_increment.into()),
      is_required: Set(is_required.into()),
      is_insert: Set(is_insert.into()),
      is_edit: Set(is_edit.into()),
      is_list: Set(is_list.into()),
      is_query: Set("0".into()),
      query_type: Set("EQ".into()),
      html_type: Set(gu::infer_html_type(&col.column_name, java_type, gu::is_text_type(&col.column_type)).into()),
      dict_type: Set(String::new()),
      sort: Set(sort),
      create_by: Set(String::new()),
      update_by: Set(String::new()),
      remark: Set(String::new()),
      create_time: Set(Some(now)),
      update_time: Set(Some(now)),
      ..Default::default()
    }
  }

  // 导入表（从 DB 读结构，建 gen_table + gen_table_column）
  pub async fn import_tables(state: &AppState, table_names: Vec<String>) -> AppResult<()> {
    for table_name in table_names {
      if table_name.is_empty() {
        continue;
      }
      let exist = gen_table::Entity::find()
        .filter(gen_table::Column::TableName.eq(&table_name))
        .one(&state.db_admin)
        .await
        .db_err()?;
      if exist.is_some() {
        continue;
      }
      let business_name = gu::to_camel_case(&gu::strip_table_prefix(&table_name));
      let now = time_utils::now_utc();
      let model = gen_table::ActiveModel {
        table_name: Set(table_name.clone()),
        table_comment: Set(String::new()),
        class_name: Set(gu::to_pascal_case(&gu::strip_table_prefix(&table_name))),
        business_name: Set(business_name.clone()),
        module_name: Set("system".into()),
        function_name: Set(business_name),
        tpl_category: Set("crud".into()),
        gen_type: Set("0".into()),
        gen_path: Set("/".into()),
        package_name: Set(String::new()),
        tree_code: Set(String::new()),
        tree_parent_code: Set(String::new()),
        tree_name: Set(String::new()),
        sub_table_name: Set(String::new()),
        sub_table_fk_name: Set(String::new()),
        function_author: Set(String::new()),
        create_by: Set(String::new()),
        update_by: Set(String::new()),
        remark: Set(String::new()),
        create_time: Set(Some(now)),
        update_time: Set(Some(now)),
        ..Default::default()
      };
      let res = gen_table::Entity::insert(model).exec(&state.db_admin).await.db_err()?;
      let table_id = res.last_insert_id;
      let db_cols = Self::read_db_columns(state, &table_name).await?;
      let col_models: Vec<_> = db_cols
        .iter()
        .enumerate()
        .map(|(i, c)| Self::build_column(table_id, c, i as i32 + 1))
        .collect();
      if !col_models.is_empty() {
        gen_table_column::Entity::insert_many(col_models).exec(&state.db_admin).await.db_err()?;
      }
    }
    Ok(())
  }

  // 修改生成配置（表字段 + 各列）
  pub async fn update(state: &AppState, table: gen_table::Model, columns: Vec<gen_table_column::Model>) -> AppResult<()> {
    let exist = gen_table::Entity::find_by_id(table.table_id)
      .one(&state.db_admin)
      .await
      .db_err()?;
    let Some(exist) = exist else { return Ok(()) };
    let mut active: gen_table::ActiveModel = exist.into();
    active.table_comment = Set(table.table_comment);
    active.class_name = Set(table.class_name);
    active.function_name = Set(table.function_name);
    active.function_author = Set(table.function_author);
    active.remark = Set(table.remark);
    active.gen_type = Set(table.gen_type);
    active.gen_path = Set(table.gen_path);
    active.module_name = Set(table.module_name);
    active.business_name = Set(table.business_name);
    active.package_name = Set(table.package_name);
    active.parent_menu_id = Set(table.parent_menu_id);
    active.tpl_category = Set(table.tpl_category);
    active.tree_code = Set(table.tree_code);
    active.tree_name = Set(table.tree_name);
    active.tree_parent_code = Set(table.tree_parent_code);
    active.sub_table_name = Set(table.sub_table_name);
    active.sub_table_fk_name = Set(table.sub_table_fk_name);
    active.update_time = Set(Some(time_utils::now_utc()));
    active.update(&state.db_admin).await.db_err()?;

    for col in columns {
      if col.column_id == 0 {
        continue;
      }
      let Some(found) = gen_table_column::Entity::find_by_id(col.column_id).one(&state.db_admin).await.db_err()? else {
        continue;
      };
      let mut ca: gen_table_column::ActiveModel = found.into();
      ca.column_comment = Set(col.column_comment);
      ca.java_type = Set(col.java_type);
      ca.java_field = Set(col.java_field);
      ca.is_insert = Set(col.is_insert);
      ca.is_edit = Set(col.is_edit);
      ca.is_list = Set(col.is_list);
      ca.is_query = Set(col.is_query);
      ca.is_required = Set(col.is_required);
      ca.query_type = Set(col.query_type);
      ca.html_type = Set(col.html_type);
      ca.dict_type = Set(col.dict_type);
      ca.sort = Set(col.sort);
      ca.update_time = Set(Some(time_utils::now_utc()));
      ca.update(&state.db_admin).await.db_err()?;
    }
    Ok(())
  }

  // 删除生成配置（表 + 字段）
  pub async fn delete(state: &AppState, table_ids: Vec<i64>) -> AppResult<()> {
    gen_table::Entity::delete_many()
      .filter(gen_table::Column::TableId.is_in(table_ids.clone()))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    gen_table_column::Entity::delete_many()
      .filter(gen_table_column::Column::TableId.is_in(table_ids))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Ok(())
  }

  // 预览
  pub async fn preview(state: &AppState, table_id: i64) -> AppResult<std::collections::HashMap<String, String>> {
    let (table, cols) = Self::get_info(state, table_id).await?;
    Ok(gen_templates::render_all(&table, &cols))
  }

  // 生成到磁盘（沙箱 codegen-output 内）
  pub async fn gen_code(state: &AppState, table_name: &str) -> AppResult<String> {
    let table = gen_table::Entity::find()
      .filter(gen_table::Column::TableName.eq(table_name))
      .one(&state.db_admin)
      .await
      .db_err()?
      .ok_or_else(|| AppError::BadRequest("未导入该表，请先导入".into()))?;
    let cols = gen_table_column::Entity::find()
      .filter(gen_table_column::Column::TableId.eq(table.table_id))
      .order_by_asc(gen_table_column::Column::Sort)
      .all(&state.db_admin)
      .await
      .db_err()?;
    let files = gen_templates::render_all(&table, &cols);
    let out_dir = Self::resolve_out_dir(&table)?;
    for (rel, content) in files {
      let full = out_dir.join(&rel);
      if let Some(parent) = full.parent() {
        std::fs::create_dir_all(parent).map_err(|e| AppError::Internal(format!("建目录失败: {e}")))?;
      }
      std::fs::write(&full, content).map_err(|e| AppError::Internal(format!("写文件失败: {e}")))?;
    }
    Ok(out_dir.to_string_lossy().to_string())
  }

  // 输出目录限定在沙箱根（codegen-output）内，防路径逃逸（对齐 NestJS resolveOutDir）
  fn resolve_out_dir(table: &gen_table::Model) -> AppResult<PathBuf> {
    let cwd = std::env::current_dir().map_err(|e| AppError::Internal(e.to_string()))?;
    let sandbox_root = cwd.join("codegen-output");
    let sandbox_root = sandbox_root.canonicalize().unwrap_or(sandbox_root);
    let sub = if table.gen_type == "1" && !table.gen_path.is_empty() && table.gen_path != "/" {
      table.gen_path.trim_start_matches(['/', '\\']).to_string()
    } else if !table.business_name.is_empty() {
      table.business_name.clone()
    } else {
      "gen".to_string()
    };
    let out_dir = sandbox_root.join(&sub);
    // 规范化校验：拼接后必须仍位于沙箱根内
    let normalized = normalize_path(&out_dir);
    if normalized != sandbox_root && !normalized.starts_with(&sandbox_root) {
      return Err(AppError::BadRequest("生成路径越界，必须位于 codegen-output 沙箱目录内".into()));
    }
    Ok(normalized)
  }

  // 同步数据库：新增列补入，删除列移除，已有列配置保留
  pub async fn synch_db(state: &AppState, table_name: &str) -> AppResult<()> {
    let table = match gen_table::Entity::find()
      .filter(gen_table::Column::TableName.eq(table_name))
      .one(&state.db_admin)
      .await
      .db_err()?
    {
      Some(t) => t,
      None => return Ok(()), // 未导入的表直接跳过
    };
    let db_cols = Self::read_db_columns(state, table_name).await?;
    let existing = gen_table_column::Entity::find()
      .filter(gen_table_column::Column::TableId.eq(table.table_id))
      .all(&state.db_admin)
      .await
      .db_err()?;
    let existing_names: HashSet<String> = existing.iter().map(|c| c.column_name.clone()).collect();
    let db_names: HashSet<String> = db_cols.iter().map(|c| c.column_name.clone()).collect();

    let to_add: Vec<_> = db_cols
      .iter()
      .enumerate()
      .filter(|(_, c)| !existing_names.contains(&c.column_name))
      .map(|(i, c)| Self::build_column(table.table_id, c, existing.len() as i32 + i as i32 + 1))
      .collect();
    if !to_add.is_empty() {
      gen_table_column::Entity::insert_many(to_add).exec(&state.db_admin).await.db_err()?;
    }
    let remove_ids: Vec<i64> = existing
      .iter()
      .filter(|c| !db_names.contains(&c.column_name))
      .map(|c| c.column_id)
      .collect();
    if !remove_ids.is_empty() {
      gen_table_column::Entity::delete_many()
        .filter(gen_table_column::Column::ColumnId.is_in(remove_ids))
        .exec(&state.db_admin)
        .await
        .db_err()?;
    }
    Ok(())
  }
}

// 规范化路径（解析 . 与 ..，不触碰文件系统）
fn normalize_path(p: &Path) -> PathBuf {
  let mut out = PathBuf::new();
  for comp in p.components() {
    match comp {
      std::path::Component::ParentDir => {
        out.pop();
      }
      std::path::Component::CurDir => {}
      other => out.push(other.as_os_str()),
    }
  }
  out
}
