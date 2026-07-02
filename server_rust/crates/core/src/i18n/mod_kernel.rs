use std::sync::LazyLock;

use regex::Regex;

use super::locales::{CATALOGS, DEFAULT_LANG};

// i18n 内核，与 NestJS server/src/common/i18n/i18n.ts 对齐
// Rust 无 AsyncLocalStorage：用 tokio::task_local! 贯穿请求链路（中间件 scope 包裹下游），
// AppError::into_response 同步读取当前语言渲染 msg

tokio::task_local! {
  static CURRENT_LANG: String;
}

// 三个开关对齐 env.ts：I18N_ENABLED=false 关闭协商固定默认语言；I18N_FORCE_LANG 强制锁定；I18N_DEFAULT_LANG 兜底语言
static I18N_ENABLED: LazyLock<bool> =
  LazyLock::new(|| std::env::var("I18N_ENABLED").map(|v| v != "false").unwrap_or(true));
static I18N_DEFAULT_LANG: LazyLock<String> =
  LazyLock::new(|| std::env::var("I18N_DEFAULT_LANG").unwrap_or_else(|_| DEFAULT_LANG.to_string()));
static I18N_FORCE_LANG: LazyLock<Option<String>> =
  LazyLock::new(|| std::env::var("I18N_FORCE_LANG").ok().filter(|v| !v.is_empty()));

static PLACEHOLDER_RE: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\{(\w+)\}").unwrap());

// 默认/兜底语言：优先 env 配置，回退内置 DEFAULT_LANG
fn default_lang() -> &'static str {
  if I18N_DEFAULT_LANG.is_empty() {
    DEFAULT_LANG
  } else {
    I18N_DEFAULT_LANG.as_str()
  }
}

// get_lang 取当前请求语言（task_local 缺失时回退默认）
pub fn get_lang() -> String {
  CURRENT_LANG
    .try_with(|lang| lang.clone())
    .unwrap_or_else(|_| default_lang().to_string())
}

// run_with_lang 在指定语言上下文内执行下游 future（中间件用）
pub async fn run_with_lang<F, T>(lang: String, fut: F) -> T
where
  F: std::future::Future<Output = T>,
{
  CURRENT_LANG.scope(lang, fut).await
}

// t 翻译：按语言查目录，缺失回退默认语言、再回退内置默认、最后回退 key 本身；支持 {name} 占位
pub fn t(key: &str, args: Option<&[(&str, String)]>) -> String {
  let lang = get_lang();
  let text = CATALOGS
    .get(lang.as_str())
    .and_then(|c| c.get(key))
    .or_else(|| CATALOGS.get(default_lang()).and_then(|c| c.get(key)))
    .or_else(|| CATALOGS.get(DEFAULT_LANG).and_then(|c| c.get(key)))
    .copied()
    .unwrap_or(key);
  let Some(args) = args else {
    return text.to_string();
  };
  PLACEHOLDER_RE
    .replace_all(text, |caps: &regex::Captures| {
      let name = &caps[1];
      match args.iter().find(|(k, _)| *k == name) {
        Some((_, v)) => v.clone(),
        None => caps[0].to_string(),
      }
    })
    .into_owned()
}

// get_catalog 取整个语言包（前端 i18n 拉取用）
pub fn get_catalog(lang: &str) -> &'static std::collections::HashMap<&'static str, &'static str> {
  CATALOGS
    .get(lang)
    .or_else(|| CATALOGS.get(default_lang()))
    .unwrap_or_else(|| CATALOGS.get(DEFAULT_LANG).unwrap())
}

// supported_langs 支持的语言列表
pub fn supported_langs() -> Vec<&'static str> {
  CATALOGS.keys().copied().collect()
}

// parse_lang 解析 Accept-Language：取首个语言标签，精确命中优先，再按前缀宽松匹配，否则默认
fn parse_lang(header: &str) -> String {
  let first = header.split(',').next().unwrap_or("").trim();
  if first.is_empty() {
    return default_lang().to_string();
  }
  if CATALOGS.contains_key(first) {
    return first.to_string();
  }
  let prefix = first.split('-').next().unwrap_or(first);
  CATALOGS
    .keys()
    .find(|lang| lang.starts_with(prefix))
    .map(|lang| lang.to_string())
    .unwrap_or_else(|| default_lang().to_string())
}

// resolve_lang 综合 env 开关 + 请求头算出本请求语言（中间件用）
pub fn resolve_lang(accept_language: &str) -> String {
  if !*I18N_ENABLED || I18N_FORCE_LANG.is_some() {
    return I18N_FORCE_LANG
      .clone()
      .unwrap_or_else(|| default_lang().to_string());
  }
  parse_lang(accept_language)
}
