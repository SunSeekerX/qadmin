// 代码生成模板（纯函数）：GenTable + 列 → 各产物源码。产物面向 Rust(Axum+SeaORM) 基座 + Vue3/ElementPlus
// 对齐 NestJS gen_templates.ts 的结构，后端产物改为 Rust
use std::collections::HashMap;

use crate::entities::{gen_table, gen_table_column};
use crate::gen_utils as gu;

struct Ctx {
  class_name: String,
  business_name: String,
  module_name: String,
  function_name: String,
  route_path: String,
  perm: String,
  pk_field: String,
  pk_column: String,
}

fn build_ctx(table: &gen_table::Model, columns: &[gen_table_column::Model]) -> Ctx {
  let class_name = if table.class_name.is_empty() {
    gu::to_pascal_case(&gu::strip_table_prefix(&table.table_name))
  } else {
    table.class_name.clone()
  };
  let business_name = if table.business_name.is_empty() {
    gu::to_camel_case(&gu::strip_table_prefix(&table.table_name))
  } else {
    table.business_name.clone()
  };
  let module_name = if table.module_name.is_empty() { "system".to_string() } else { table.module_name.clone() };
  let function_name = if !table.function_name.is_empty() {
    table.function_name.clone()
  } else if !table.table_comment.is_empty() {
    table.table_comment.clone()
  } else {
    class_name.clone()
  };
  let pk = columns.iter().find(|c| c.is_pk == "1").or_else(|| columns.first());
  let (pk_field, pk_column) = match pk {
    Some(c) => (c.java_field.clone(), c.column_name.clone()),
    None => ("id".to_string(), "id".to_string()),
  };
  Ctx {
    route_path: format!("{}/{}", module_name, business_name),
    perm: format!("{}:{}", module_name, business_name),
    class_name,
    business_name,
    module_name,
    function_name,
    pk_field,
    pk_column,
  }
}

fn safe(s: &str) -> String {
  s.replace('\'', "").replace('\n', " ")
}

fn biz_columns(columns: &[gen_table_column::Model]) -> Vec<&gen_table_column::Model> {
  columns
    .iter()
    .filter(|c| c.is_pk != "1" && !gu::is_base_column(&c.column_name))
    .collect()
}

fn query_columns(columns: &[gen_table_column::Model]) -> Vec<&gen_table_column::Model> {
  columns.iter().filter(|c| c.is_query == "1" && c.is_pk != "1").collect()
}

// ========== Rust SeaORM 实体 ==========
fn render_entity(ctx: &Ctx, table: &gen_table::Model, columns: &[gen_table_column::Model]) -> String {
  let mut s = String::new();
  s.push_str("use sea_orm::entity::prelude::*;\nuse serde::{Deserialize, Serialize};\n\n");
  s.push_str(&format!("// {}，对应表 {}\n", ctx.function_name, table.table_name));
  s.push_str("#[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]\n");
  s.push_str(&format!("#[sea_orm(table_name = \"{}\")]\n", table.table_name));
  s.push_str("#[serde(rename_all = \"camelCase\")]\npub struct Model {\n");
  s.push_str("  #[sea_orm(primary_key)]\n");
  s.push_str(&format!("  pub {}: i64,\n", ctx.pk_field));
  for col in biz_columns(columns) {
    let rust_type = gu::java_to_rust_type(&col.java_type);
    s.push_str(&format!("  pub {}: {},\n", col.java_field, rust_type));
  }
  s.push_str("}\n\n#[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]\npub enum Relation {}\nimpl ActiveModelBehavior for ActiveModel {}\n");
  s
}

// ========== Rust service ==========
fn render_service(ctx: &Ctx, columns: &[gen_table_column::Model]) -> String {
  let c = &ctx.class_name;
  let pk = gu::to_pascal_case(&ctx.pk_column);
  // 查询条件过滤（对齐 NestJS 生成器 queryType：LIKE 模糊，其余等值）
  let q_cols = query_columns(columns);
  let mut filters = String::new();
  for col in &q_cols {
    let field = &col.java_field;
    let column = gu::to_pascal_case(&col.column_name);
    if col.query_type == "LIKE" {
      filters.push_str(&format!(
        "    if let Some(v) = query.{field}.as_deref().filter(|s| !s.is_empty()) {{\n      q = q.filter(ent::Column::{column}.contains(v));\n    }}\n"
      ));
    } else {
      filters.push_str(&format!(
        "    if let Some(v) = query.{field}.as_deref().filter(|s| !s.is_empty()) {{\n      q = q.filter(ent::Column::{column}.eq(v));\n    }}\n"
      ));
    }
  }
  format!(
    "use sea_orm::*;\n\nuse qadmin_core::error::{{AppResult, IntoDatabaseError}};\nuse qadmin_infra::app_state::AppState;\n\nuse super::entity::{{self as ent, Entity, Model, ActiveModel}};\nuse super::handler::ListQuery;\n\npub struct {c}Service;\n\nimpl {c}Service {{\n  pub async fn list(state: &AppState, query: &ListQuery, offset: u64, limit: u64) -> AppResult<(Vec<Model>, u64)> {{\n    let mut q = Entity::find();\n{filters}    let total = q.clone().count(&state.db_admin).await.db_err()?;\n    let rows = q.order_by_desc(ent::Column::{pk}).offset(Some(offset)).limit(Some(limit)).all(&state.db_admin).await.db_err()?;\n    Ok((rows, total))\n  }}\n\n  pub async fn create(state: &AppState, model: ActiveModel) -> AppResult<()> {{\n    Entity::insert(model).exec(&state.db_admin).await.db_err()?;\n    Ok(())\n  }}\n\n  pub async fn update(state: &AppState, model: ActiveModel) -> AppResult<()> {{\n    model.update(&state.db_admin).await.db_err()?;\n    Ok(())\n  }}\n\n  pub async fn delete(state: &AppState, ids: Vec<i64>) -> AppResult<()> {{\n    Entity::delete_many().filter(ent::Column::{pk}.is_in(ids)).exec(&state.db_admin).await.db_err()?;\n    Ok(())\n  }}\n}}\n",
  )
}

// ========== Rust handler ==========
fn render_handler(ctx: &Ctx, columns: &[gen_table_column::Model]) -> String {
  let c = &ctx.class_name;
  // ListQuery 查询字段（对齐前端 queryParams：分页 + 各查询列，均为可选字符串）
  let q_cols = query_columns(columns);
  let mut query_fields = String::new();
  for col in &q_cols {
    query_fields.push_str(&format!("  pub {}: Option<String>,\n", col.java_field));
  }
  format!(
    "use axum::extract::{{Path, Query, State}};\nuse axum::Json;\nuse sea_orm::ActiveModelTrait;\nuse serde::Deserialize;\nuse serde_json::Value;\n\nuse qadmin_core::error::{{AppError, AppResult}};\nuse qadmin_core::pagination::PaginationParams;\nuse qadmin_core::response::{{ApiResponse, PageData}};\nuse qadmin_infra::app_state::AppState;\n\nuse super::entity::{{ActiveModel, Model}};\nuse super::service::{c}Service;\n\n#[derive(Debug, Deserialize)]\n#[serde(rename_all = \"camelCase\")]\npub struct ListQuery {{\n  #[serde(flatten)]\n  pub pagination: PaginationParams,\n{query_fields}}}\n\npub async fn list(State(state): State<AppState>, Query(q): Query<ListQuery>) -> AppResult<ApiResponse<PageData<Model>>> {{\n  let (rows, total) = {c}Service::list(&state, &q, q.pagination.offset(), q.pagination.limit()).await?;\n  Ok(ApiResponse::success(PageData::new(rows, total)))\n}}\n\npub async fn create(State(state): State<AppState>, Json(body): Json<Value>) -> AppResult<ApiResponse<()>> {{\n  let model = ActiveModel::from_json(body).map_err(|e| AppError::BadRequest(format!(\"参数错误: {{e}}\")))?;\n  {c}Service::create(&state, model).await?;\n  Ok(ApiResponse::ok_created())\n}}\n\npub async fn update(State(state): State<AppState>, Json(body): Json<Value>) -> AppResult<ApiResponse<()>> {{\n  let model = ActiveModel::from_json(body).map_err(|e| AppError::BadRequest(format!(\"参数错误: {{e}}\")))?;\n  {c}Service::update(&state, model).await?;\n  Ok(ApiResponse::ok())\n}}\n\npub async fn remove(State(state): State<AppState>, Path(ids): Path<String>) -> AppResult<ApiResponse<()>> {{\n  let id_list: Vec<i64> = ids.split(',').filter_map(|s| s.trim().parse().ok()).collect();\n  {c}Service::delete(&state, id_list).await?;\n  Ok(ApiResponse::ok())\n}}\n",
  )
}

// ========== Rust routes ==========
fn render_routes(ctx: &Ctx) -> String {
  format!(
    "use axum::routing::{{get, post, put, delete}};\nuse axum::Router;\n\nuse qadmin_infra::app_state::AppState;\n\nuse super::handler;\n\npub fn routes(state: AppState) -> Router {{\n  Router::new()\n    .route(\"/{path}/list\", get(handler::list))\n    .route(\"/{path}\", post(handler::create))\n    .route(\"/{path}\", put(handler::update))\n    .route(\"/{path}/{{ids}}\", delete(handler::remove))\n    .with_state(state)\n}}\n",
    path = ctx.route_path,
  )
}

// ========== 前端 api ==========
fn render_api(ctx: &Ctx) -> String {
  let c = &ctx.class_name;
  let p = &ctx.route_path;
  format!(
    "import request from '@/libs/request'\n\n// {fname}\nexport const list{c}Api = (params) => request({{ url: '/{p}/list', method: 'GET', params }})\nexport const create{c}Api = (data) => request({{ url: '/{p}', method: 'POST', data }})\nexport const update{c}Api = (data) => request({{ url: '/{p}', method: 'PUT', data }})\nexport const delete{c}Api = (ids) => request({{ url: `/{p}/${{ids}}`, method: 'DELETE' }})\n",
    fname = ctx.function_name,
    c = c,
    p = p,
  )
}

// ========== 前端 Vue 页面 ==========
fn render_vue(ctx: &Ctx, columns: &[gen_table_column::Model]) -> String {
  let c = &ctx.class_name;
  let list_cols: Vec<_> = columns.iter().filter(|c| c.is_pk != "1" && c.is_list == "1").collect();
  let form_cols: Vec<_> = columns.iter().filter(|c| c.is_pk != "1" && (c.is_insert == "1" || c.is_edit == "1")).collect();
  let query_cols = query_columns(columns);
  let mut s = String::new();
  s.push_str("<template>\n  <div class=\"app-container\">\n");
  if !query_cols.is_empty() {
    s.push_str("    <el-form :model=\"queryParams\" ref=\"queryRef\" :inline=\"true\">\n");
    for col in &query_cols {
      s.push_str(&format!("      <el-form-item label=\"{}\" prop=\"{}\">\n", safe(&col.column_comment), col.java_field));
      s.push_str(&format!("        <el-input v-model=\"queryParams.{}\" placeholder=\"请输入{}\" clearable @keyup.enter=\"handleQuery\" />\n", col.java_field, safe(&col.column_comment)));
      s.push_str("      </el-form-item>\n");
    }
    s.push_str("      <el-form-item>\n        <el-button type=\"primary\" icon=\"Search\" @click=\"handleQuery\">搜索</el-button>\n        <el-button icon=\"Refresh\" @click=\"resetQuery\">重置</el-button>\n      </el-form-item>\n    </el-form>\n");
  }
  s.push_str("    <el-row :gutter=\"10\" class=\"mb-2\">\n");
  s.push_str(&format!("      <el-col :span=\"1.5\"><el-button type=\"primary\" plain icon=\"Plus\" @click=\"handleAdd\" v-hasPermi=\"['{}:add']\">新增</el-button></el-col>\n", ctx.perm));
  s.push_str("    </el-row>\n    <el-table v-loading=\"loading\" :data=\"list\" @selection-change=\"handleSelectionChange\">\n      <el-table-column type=\"selection\" width=\"55\" align=\"center\" />\n");
  for col in &list_cols {
    s.push_str(&format!("      <el-table-column label=\"{}\" align=\"center\" prop=\"{}\" />\n", safe(&col.column_comment), col.java_field));
  }
  s.push_str("      <el-table-column label=\"操作\" align=\"center\" width=\"160\">\n        <template #default=\"scope\">\n");
  s.push_str(&format!("          <el-button link type=\"primary\" icon=\"Edit\" @click=\"handleUpdate(scope.row)\" v-hasPermi=\"['{}:edit']\">修改</el-button>\n", ctx.perm));
  s.push_str(&format!("          <el-button link type=\"primary\" icon=\"Delete\" @click=\"handleDelete(scope.row)\" v-hasPermi=\"['{}:remove']\">删除</el-button>\n", ctx.perm));
  s.push_str("        </template>\n      </el-table-column>\n    </el-table>\n");
  s.push_str("    <pagination v-show=\"total > 0\" :total=\"total\" v-model:page=\"queryParams.pageNum\" v-model:limit=\"queryParams.pageSize\" @pagination=\"getList\" />\n");
  s.push_str("    <el-dialog :title=\"title\" v-model=\"open\" width=\"500px\" append-to-body>\n      <el-form ref=\"formRef\" :model=\"form\" label-width=\"100px\">\n");
  for col in &form_cols {
    s.push_str(&format!("        <el-form-item label=\"{}\" prop=\"{}\">\n", safe(&col.column_comment), col.java_field));
    if col.html_type == "textarea" {
      s.push_str(&format!("          <el-input v-model=\"form.{}\" type=\"textarea\" placeholder=\"请输入{}\" />\n", col.java_field, safe(&col.column_comment)));
    } else {
      s.push_str(&format!("          <el-input v-model=\"form.{}\" placeholder=\"请输入{}\" />\n", col.java_field, safe(&col.column_comment)));
    }
    s.push_str("        </el-form-item>\n");
  }
  s.push_str("      </el-form>\n      <template #footer>\n        <el-button type=\"primary\" @click=\"submitForm\">确 定</el-button>\n        <el-button @click=\"cancel\">取 消</el-button>\n      </template>\n    </el-dialog>\n  </div>\n</template>\n\n");
  s.push_str("<script setup>\n");
  s.push_str(&format!("import {{ list{c}Api, create{c}Api, update{c}Api, delete{c}Api }} from './http_api'\n\n", c = c));
  s.push_str("const { proxy } = getCurrentInstance()\n");
  s.push_str("const list = ref([])\nconst open = ref(false)\nconst loading = ref(true)\nconst ids = ref([])\nconst total = ref(0)\nconst title = ref('')\n");
  let q_init: String = query_cols.iter().map(|c| format!(", {}: undefined", c.java_field)).collect();
  s.push_str(&format!("const queryParams = ref({{ pageNum: 1, pageSize: 10{} }})\nconst form = ref({{}})\nconst formRef = ref()\nconst queryRef = ref()\n\n", q_init));
  s.push_str(&format!("function getList() {{\n  loading.value = true\n  list{c}Api(queryParams.value).then((response) => {{\n    list.value = response.data.rows\n    total.value = response.data.total\n    loading.value = false\n  }})\n}}\n", c = c));
  s.push_str("function handleQuery() { queryParams.value.pageNum = 1; getList() }\n");
  s.push_str("function resetQuery() { proxy.resetForm('queryRef'); handleQuery() }\n");
  s.push_str(&format!("function handleSelectionChange(selection) {{ ids.value = selection.map((item) => item.{}) }}\n", ctx.pk_field));
  s.push_str("function reset() { form.value = {}; proxy.resetForm('formRef') }\n");
  s.push_str("function cancel() { open.value = false; reset() }\n");
  s.push_str(&format!("function handleAdd() {{ reset(); open.value = true; title.value = '新增{}' }}\n", ctx.function_name));
  s.push_str(&format!("function handleUpdate(row) {{ reset(); form.value = {{ ...row }}; open.value = true; title.value = '修改{}' }}\n", ctx.function_name));
  s.push_str(&format!("function submitForm() {{\n  const action = form.value.{pk} ? update{c}Api : create{c}Api\n  action(form.value).then(() => {{\n    proxy.$modal.msgSuccess(form.value.{pk} ? '修改成功' : '新增成功')\n    open.value = false\n    getList()\n  }})\n}}\n", pk = ctx.pk_field, c = c));
  s.push_str(&format!("function handleDelete(row) {{\n  const delIds = row ? [row.{pk}] : ids.value\n  proxy.$modal.confirm('确认删除选中的{fname}？').then(() => {{\n    return delete{c}Api(delIds.join(','))\n  }}).then(() => {{ getList(); proxy.$modal.msgSuccess('删除成功') }}).catch(() => {{}})\n}}\n", pk = ctx.pk_field, fname = ctx.function_name, c = c));
  s.push_str("\ngetList()\n</script>\n");
  s
}

// ========== 菜单 SQL ==========
fn render_sql(ctx: &Ctx, table: &gen_table::Model) -> String {
  let parent = table.parent_menu_id.unwrap_or(0);
  format!(
    "-- {fname} 菜单与按钮权限（菜单ID 按本项目实际取值调整）\nINSERT INTO `sys_menu` (`menu_name`, `parent_menu_id`, `order_num`, `path`, `component`, `menu_type`, `perms`, `icon`)\nVALUES ('{fname}', {parent}, 1, '{bname}', '{mod}/{bname}/index', 'C', '{perm}:list', '#');\n",
    fname = ctx.function_name,
    parent = parent,
    bname = ctx.business_name,
    mod = ctx.module_name,
    perm = ctx.perm,
  )
}

// 生成全部产物：返回 { 相对路径: 源码 }
pub fn render_all(table: &gen_table::Model, columns: &[gen_table_column::Model]) -> HashMap<String, String> {
  let ctx = build_ctx(table, columns);
  let base = format!("{}/{}", ctx.module_name, ctx.business_name);
  let mut out = HashMap::new();
  out.insert(format!("server_rust/{}/entity.rs", base), render_entity(&ctx, table, columns));
  out.insert(format!("server_rust/{}/service.rs", base), render_service(&ctx, columns));
  out.insert(format!("server_rust/{}/handler.rs", base), render_handler(&ctx, columns));
  out.insert(format!("server_rust/{}/routes.rs", base), render_routes(&ctx));
  out.insert(format!("ui/views/{}/index.vue", base), render_vue(&ctx, columns));
  out.insert(format!("ui/views/{}/http_api.js", base), render_api(&ctx));
  out.insert(format!("sql/{}_menu.sql", ctx.business_name), render_sql(&ctx, table));
  out
}


