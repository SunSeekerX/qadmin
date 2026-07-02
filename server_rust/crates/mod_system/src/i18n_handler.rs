use std::collections::HashMap;

use axum::extract::{Path, Query};

use qadmin_core::error::AppResult;
use qadmin_core::i18n;
use qadmin_core::response::ApiResponse;

// 国际化文案接口（公开），对齐 NestJS I18nController（/system/i18n）

// 支持的语言列表
pub async fn langs() -> AppResult<ApiResponse<Vec<&'static str>>> {
  Ok(ApiResponse::success(i18n::supported_langs()))
}

// 某语言的完整文案包，前端 i18n 拉取
pub async fn catalog(Path(lang): Path<String>) -> AppResult<ApiResponse<HashMap<String, String>>> {
  let map = i18n::get_catalog(&lang)
    .iter()
    .map(|(k, v)| (k.to_string(), v.to_string()))
    .collect();
  Ok(ApiResponse::success(map))
}

#[derive(serde::Deserialize)]
pub struct TranslateQuery {
  pub key: String,
}

// 翻译单个 key（按本请求语言，task_local 已建立）
pub async fn translate(Query(q): Query<TranslateQuery>) -> AppResult<ApiResponse<String>> {
  Ok(ApiResponse::success(i18n::t(&q.key, None)))
}
