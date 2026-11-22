// 敏感词模块，对齐 NestJS sensitive_word。表 sensitive_word 全局共享（不隔离租户）
pub mod entity {
  use sea_orm::entity::prelude::*;
  use serde::{Deserialize, Serialize};

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[sea_orm(table_name = "sensitive_word")]
  #[serde(rename_all = "camelCase")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i64,
    #[sea_orm(column_type = "String(StringLen::N(64))")]
    pub word: String,
    #[sea_orm(column_type = "Char(Some(1))")]
    pub status: String,
    pub create_time: DateTime,
    pub update_time: DateTime,
    #[sea_orm(column_type = "String(StringLen::N(30))", nullable)]
    pub create_by: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(30))", nullable)]
    pub update_by: Option<String>,
    #[sea_orm(column_type = "Text", nullable)]
    pub remark: Option<String>,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}
  impl ActiveModelBehavior for ActiveModel {}
}

mod trie {
  use std::collections::HashMap;

  // DFA trie（对齐 NestJS buildTrie/matchAll/replaceAll）
  #[derive(Default)]
  pub struct TrieNode {
    children: HashMap<char, TrieNode>,
    end: bool,
  }

  pub fn build(words: &[String]) -> TrieNode {
    let mut root = TrieNode::default();
    for word in words {
      if word.is_empty() {
        continue;
      }
      let mut node = &mut root;
      for ch in word.chars() {
        node = node.children.entry(ch).or_default();
      }
      node.end = true;
    }
    root
  }

  // 返回命中的敏感词（去重，保序）
  pub fn match_all(root: &TrieNode, text: &str) -> Vec<String> {
    let chars: Vec<char> = text.chars().collect();
    let mut seen = std::collections::HashSet::new();
    let mut out = Vec::new();
    for i in 0..chars.len() {
      let mut node = root;
      for (j, &item) in chars.iter().enumerate().skip(i) {
        match node.children.get(&item) {
          Some(next) => {
            node = next;
            if node.end {
              let w: String = chars[i..=j].iter().collect();
              if seen.insert(w.clone()) {
                out.push(w);
              }
            }
          }
          None => break,
        }
      }
    }
    out
  }

  // 将命中的敏感词替换为掩码字符
  pub fn replace_all(root: &TrieNode, text: &str, mask: char) -> String {
    let mut chars: Vec<char> = text.chars().collect();
    let n = chars.len();
    for i in 0..n {
      let mut node = root;
      let mut last_end: i64 = -1;
      for (j, &item) in chars.iter().enumerate().skip(i) {
        match node.children.get(&item) {
          Some(next) => {
            node = next;
            if node.end {
              last_end = j as i64 + 1;
            }
          }
          None => break,
        }
      }
      let mut k = i;
      while (k as i64) < last_end {
        chars[k] = mask;
        k += 1;
      }
    }
    chars.into_iter().collect()
  }
}

use std::sync::{LazyLock, RwLock};

use axum::extract::{Path, Query, State};
use axum::routing::{delete, get, post, put};
use axum::{Extension, Json, Router};
use sea_orm::*;
use serde::Deserialize;
use serde_json::{json, Value};
use validator::Validate;

use qadmin_core::auth::{perm, CurrentUser, RouteMetadata};
use qadmin_core::error::{AppError, AppResult, IntoDatabaseError};
use qadmin_core::pagination::PaginationParams;
use qadmin_core::redis_keys;
use qadmin_core::response::{ApiResponse, PageData};
use qadmin_core::time_utils;
use qadmin_infra::app_state::AppState;
use fred::prelude::*;

// L1 进程内 DFA（全局，对齐 NestJS 进程内 trie）。写后重建；多实例靠各自写/重启自愈
static TRIE: LazyLock<RwLock<trie::TrieNode>> = LazyLock::new(|| RwLock::new(trie::build(&[])));

pub struct SensitiveWordService;

impl SensitiveWordService {
  // 从 DB 重建内存 DFA
  pub async fn reload(state: &AppState) -> AppResult<()> {
    let rows = entity::Entity::find()
      .filter(entity::Column::Status.eq("0"))
      .all(&state.db_admin)
      .await
      .db_err()?;
    let words: Vec<String> = rows.into_iter().map(|r| r.word).collect();
    let t = trie::build(&words);
    *TRIE.write().unwrap() = t;
    Ok(())
  }

  pub fn validate(text: &str) -> Vec<String> {
    if text.is_empty() {
      return vec![];
    }
    trie::match_all(&TRIE.read().unwrap(), text)
  }

  pub fn replace(text: &str, mask: char) -> String {
    if text.is_empty() {
      return text.to_string();
    }
    trie::replace_all(&TRIE.read().unwrap(), text, mask)
  }

  pub async fn list(
    state: &AppState,
    word: Option<&str>,
    status: Option<&str>,
    offset: u64,
    limit: u64,
  ) -> AppResult<(Vec<entity::Model>, u64)> {
    let mut q = entity::Entity::find();
    if let Some(w) = word.filter(|s| !s.is_empty()) {
      q = q.filter(entity::Column::Word.contains(w));
    }
    if let Some(s) = status.filter(|s| !s.is_empty()) {
      q = q.filter(entity::Column::Status.eq(s));
    }
    let total = q.clone().count(&state.db_admin).await.db_err()?;
    let rows = q
      .order_by_asc(entity::Column::CreateTime)
      .offset(Some(offset))
      .limit(Some(limit))
      .all(&state.db_admin)
      .await
      .db_err()?;
    Ok((rows, total))
  }

  pub async fn find_by_id(state: &AppState, id: i64) -> AppResult<Option<entity::Model>> {
    entity::Entity::find_by_id(id).one(&state.db_admin).await.db_err()
  }

  pub async fn add(state: &AppState, word: String, status: Option<String>, operator: &str) -> AppResult<()> {
    let now = time_utils::now_utc();
    let model = entity::ActiveModel {
      word: Set(word),
      status: Set(status.unwrap_or_else(|| "0".into())),
      create_by: Set(Some(operator.to_string())),
      update_by: Set(Some(operator.to_string())),
      create_time: Set(now),
      update_time: Set(now),
      remark: Set(Some(String::new())),
      ..Default::default()
    };
    entity::Entity::insert(model).exec(&state.db_admin).await.db_err()?;
    Self::reload(state).await
  }

  pub async fn update(state: &AppState, id: i64, word: String, status: Option<String>, operator: &str) -> AppResult<()> {
    let found = Self::find_by_id(state, id)
      .await?
      .ok_or_else(|| AppError::BadRequest("敏感词不存在".into()))?;
    let mut active: entity::ActiveModel = found.into();
    active.word = Set(word);
    if let Some(s) = status {
      active.status = Set(s);
    }
    active.update_by = Set(Some(operator.to_string()));
    active.update_time = Set(time_utils::now_utc());
    active.update(&state.db_admin).await.db_err()?;
    Self::reload(state).await
  }

  pub async fn delete(state: &AppState, ids: Vec<i64>) -> AppResult<()> {
    entity::Entity::delete_many()
      .filter(entity::Column::Id.is_in(ids))
      .exec(&state.db_admin)
      .await
      .db_err()?;
    Self::reload(state).await
  }
}

// ========== handlers ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ListQuery {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub word: Option<String>,
  pub status: Option<String>,
}

async fn list(State(state): State<AppState>, Query(q): Query<ListQuery>) -> AppResult<ApiResponse<PageData<entity::Model>>> {
  let (rows, total) = SensitiveWordService::list(&state, q.word.as_deref(), q.status.as_deref(), q.pagination.offset(), q.pagination.limit()).await?;
  Ok(ApiResponse::success(PageData::new(rows, total)))
}

#[derive(Debug, Deserialize)]
pub struct TestBody {
  pub text: String,
}

async fn test(Json(body): Json<TestBody>) -> AppResult<ApiResponse<Value>> {
  let words = SensitiveWordService::validate(&body.text);
  Ok(ApiResponse::success(json!({
    "valid": words.is_empty(),
    "words": words,
    "replaced": SensitiveWordService::replace(&body.text, '*'),
  })))
}

async fn get_one(State(state): State<AppState>, Path(id): Path<i64>) -> AppResult<ApiResponse<Option<entity::Model>>> {
  Ok(ApiResponse::success(SensitiveWordService::find_by_id(&state, id).await?))
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct WordBody {
  pub id: Option<i64>,
  #[validate(length(min = 1, max = 64, message = "敏感词长度应为1-64"))]
  pub word: String,
  pub status: Option<String>,
}

async fn add(State(state): State<AppState>, Extension(user): Extension<CurrentUser>, Json(body): Json<WordBody>) -> AppResult<ApiResponse<()>> {
  body.validate().map_err(|e| AppError::Validation(e.to_string()))?;
  let op = user_name(&state, user.user_id).await;
  SensitiveWordService::add(&state, body.word, body.status, &op).await?;
  Ok(ApiResponse::ok_created())
}

async fn update(State(state): State<AppState>, Extension(user): Extension<CurrentUser>, Json(body): Json<WordBody>) -> AppResult<ApiResponse<()>> {
  body.validate().map_err(|e| AppError::Validation(e.to_string()))?;
  let id = body.id.ok_or_else(|| AppError::BadRequest("id 必填".into()))?;
  let op = user_name(&state, user.user_id).await;
  SensitiveWordService::update(&state, id, body.word, body.status, &op).await?;
  Ok(ApiResponse::ok())
}

async fn remove(State(state): State<AppState>, Path(ids): Path<String>) -> AppResult<ApiResponse<()>> {
  let id_list: Vec<i64> = ids.split(',').filter_map(|s| s.trim().parse().ok()).collect();
  SensitiveWordService::delete(&state, id_list).await?;
  Ok(ApiResponse::ok())
}

async fn user_name(state: &AppState, user_id: i64) -> String {
  state
    .redis
    .get::<Option<String>, _>(&redis_keys::admin_name(user_id))
    .await
    .unwrap_or(None)
    .unwrap_or_else(|| "admin".to_string())
}

// 路由，对齐 NestJS（/system/sensitive-word）；test 无权限要求
pub fn routes(state: AppState) -> Router {
  let meta = |p: &str| Extension(RouteMetadata { required_perms: Some(perm(p)), ..Default::default() });
  Router::new()
    .merge(Router::new().route("/system/sensitive-word/list", get(list)).route_layer(meta("system:sensitive-word:query")))
    .merge(Router::new().route("/system/sensitive-word/test", post(test)))
    .merge(Router::new().route("/system/sensitive-word/{id}", get(get_one)).route_layer(meta("system:sensitive-word:query")))
    .merge(Router::new().route("/system/sensitive-word", post(add)).route_layer(meta("system:sensitive-word:add")))
    .merge(Router::new().route("/system/sensitive-word", put(update)).route_layer(meta("system:sensitive-word:edit")))
    .merge(Router::new().route("/system/sensitive-word/{id}", delete(remove)).route_layer(meta("system:sensitive-word:remove")))
    .with_state(state)
}
