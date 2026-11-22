//! Browser telemetry contract shared with qadmin Go/Nest; diagnostic data only.
use qadmin_core::error::{AppError, AppResult};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::{BTreeMap, HashSet};

pub const METRICS: &[&str] = &[
  "LCP",
  "INP",
  "CLS",
  "FCP",
  "TTFB",
  "route_ready",
  "action",
  "http",
  "longtask",
  "loaf",
  "dom_nodes",
  "vue_components",
];
pub fn invalid(message: impl Into<String>) -> AppError {
  AppError::Validation(message.into())
}
pub fn text(value: &Value, max: usize, empty: bool) -> AppResult<&str> {
  value
    .as_str()
    .filter(|s| (empty || !s.is_empty()) && s.len() <= max && !s.chars().any(|c| c.is_control()))
    .ok_or_else(|| invalid("文本字段无效"))
}
pub fn identifier(value: &Value, max: usize, empty: bool) -> AppResult<&str> {
  let s = text(value, max, empty)?;
  if !s.is_empty()
    && (!s.as_bytes()[0].is_ascii_alphanumeric()
      || !s
        .bytes()
        .all(|b| b.is_ascii_alphanumeric() || b"_.:-".contains(&b)))
  {
    return Err(invalid("标识格式无效"));
  }
  Ok(s)
}
pub fn number(value: &Value, min: f64, max: f64, integer: bool) -> AppResult<f64> {
  value
    .as_f64()
    .filter(|n| n.is_finite() && *n >= min && *n <= max && (!integer || n.fract() == 0.0))
    .ok_or_else(|| invalid("数值无效"))
}
#[derive(Clone, Debug, Deserialize, Serialize)]
pub struct Project {
  pub id: String,
  pub name: String,
  pub enabled: bool,
  pub origins: Vec<String>,
}
#[derive(Clone, Debug, Deserialize, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct Alerts {
  pub enabled: bool,
  pub min_samples: u32,
  pub window_minutes: u32,
  pub consecutive_windows: u32,
  pub thresholds: BTreeMap<String, f64>,
}
#[derive(Clone, Debug, Deserialize, Serialize)]
pub struct Config {
  pub enabled: bool,
  pub projects: Vec<Project>,
  pub alerts: Alerts,
}
impl Default for Config {
  fn default() -> Self {
    serde_json::from_value(json!({"enabled":true,"projects":[{"id":"qadmin","name":"qadmin","enabled":true,"origins":[]}],"alerts":{"enabled":true,"minSamples":20,"windowMinutes":15,"consecutiveWindows":2,"thresholds":{"INP":200,"LCP":2500,"CLS":0.1,"route_ready":2000,"action":1000,"http":2000}}})).unwrap()
  }
}
pub fn origin(input: &str) -> AppResult<String> {
  let url = reqwest::Url::parse(input).map_err(|_| invalid("来源无效"))?;
  if !["http", "https"].contains(&url.scheme())
    || !url.username().is_empty()
    || url.password().is_some()
    || url.path() != "/"
    || url.query().is_some()
    || url.fragment().is_some()
  {
    return Err(invalid("来源必须是HTTP(S) Origin"));
  }
  Ok(url.origin().ascii_serialization())
}
pub fn config(input: Value) -> AppResult<Config> {
  let mut c: Config = serde_json::from_value(input).map_err(|e| invalid(e.to_string()))?;
  if c.projects.is_empty()
    || c.projects.len() > 32
    || !(2..=100000).contains(&c.alerts.min_samples)
    || !(5..=60).contains(&c.alerts.window_minutes)
    || !(2..=4).contains(&c.alerts.consecutive_windows)
  {
    return Err(invalid("项目或告警范围无效"));
  }
  let mut ids = HashSet::new();
  for p in &mut c.projects {
    identifier(&json!(p.id), 64, false)?;
    text(&json!(p.name), 128, false)?;
    if !ids.insert(p.id.clone()) || p.origins.len() > 20 {
      return Err(invalid("项目重复或来源过多"));
    }
    p.origins = p
      .origins
      .iter()
      .map(|s| {
        text(&json!(s), 256, false)?;
        origin(s)
      })
      .collect::<AppResult<_>>()?;
    let mut seen = HashSet::new();
    p.origins.retain(|origin| seen.insert(origin.clone()));
  }
  for (metric, threshold) in &c.alerts.thresholds {
    if !METRICS.contains(&metric.as_str())
      || !threshold.is_finite()
      || *threshold < 0.000001
      || *threshold > 86400000.0
    {
      return Err(invalid("指标或阈值无效"));
    }
  }
  Ok(c)
}
pub fn origin_allowed(c: &Config, project: &str, request_origin: &str, own: &str) -> bool {
  let Some(p) = c.projects.iter().find(|p| p.id == project && p.enabled) else {
    return false;
  };
  if !c.enabled {
    return false;
  }
  let Ok(o) = origin(request_origin) else {
    return false;
  };
  if p.origins.is_empty() {
    origin(own).ok().as_ref() == Some(&o)
  } else {
    p.origins.contains(&o)
  }
}
pub fn batch(mut input: Value, now: i64) -> AppResult<Value> {
  for (key, max) in [
    ("project", 64),
    ("app", 32),
    ("environment", 32),
    ("sessionId", 128),
  ] {
    identifier(&input[key], max, false)?;
  }
  text(&input["release"], 128, true)?;
  if input.to_string().len() > 65536 {
    return Err(invalid("上报超过64KiB"));
  }
  let events = input["events"]
    .as_array_mut()
    .filter(|v| !v.is_empty() && v.len() <= 50)
    .ok_or_else(|| invalid("事件须为1-50条"))?;
  let mut ids = HashSet::new();
  for e in events {
    if !e.is_object() {
      return Err(invalid("事件必须为对象"));
    }
    if !ids.insert(identifier(&e["id"], 128, false)?.to_owned()) {
      return Err(invalid("同批事件ID重复"));
    }
    let at = number(
      &e["occurredAt"],
      (now - 29 * 86400000) as f64,
      (now + 60000) as f64,
      true,
    )?;
    number(&e["updatedAt"], at, (now + 60000) as f64, true)?;
    number(&e["value"], 0.0, 86400000.0, false)?;
    number(&e["sampleRate"], f64::from_bits(1), 1.0, false)?;
    if !METRICS.contains(&e["metric"].as_str().unwrap_or(""))
      || !["baseline", "diagnostic"].contains(&e["sampleClass"].as_str().unwrap_or(""))
      || !["desktop", "mobile", "tablet", "unknown"].contains(&e["device"].as_str().unwrap_or(""))
    {
      return Err(invalid("指标、采样或设备无效"));
    }
    let route = text(&e["route"], 256, false)?;
    if !route.starts_with('/') || route.contains(['?', '#']) {
      return Err(invalid("路由必须是无查询参数的模板"));
    }
    identifier(&e["browser"], 32, false)?;
    for key in ["action", "requestId", "traceId"] {
      if e[key].is_null() {
        e[key] = json!("");
      }
      identifier(&e[key], 128, true)?;
    }
    for (key, max) in [("pageSize", 1000.0), ("status", 65535.0)] {
      if e[key].is_null() {
        e[key] = json!(0)
      }
      number(&e[key], 0.0, max, true)?;
    }
    for (key, numeric) in [("durationParts", true), ("attribution", false)] {
      if e[key].is_null() {
        e[key] = json!({})
      }
      let fields = e[key]
        .as_object()
        .ok_or_else(|| invalid("附加信息必须为对象"))?;
      if fields.len() > if numeric { 12 } else { 16 } || e[key].to_string().len() > 4096 {
        return Err(invalid("附加信息过大"));
      }
      for (k, v) in fields {
        identifier(&json!(k), 64, false)?;
        if numeric {
          number(v, 0.0, 86400000.0, false)?;
        } else if v.is_number() {
          number(v, -86400000.0, 86400000.0, false)?;
        } else if !v.is_boolean() {
          text(v, 256, true)?;
        }
      }
    }
    if e["capabilities"].is_null() {
      e["capabilities"] = json!([])
    }
    let caps = e["capabilities"]
      .as_array()
      .filter(|v| v.len() <= 20)
      .ok_or_else(|| invalid("能力列表无效"))?;
    for cap in caps {
      text(cap, 64, false)?;
    }
    e.as_object_mut().unwrap().retain(|k, _| {
      [
        "id",
        "occurredAt",
        "updatedAt",
        "metric",
        "value",
        "sampleClass",
        "sampleRate",
        "route",
        "action",
        "device",
        "browser",
        "pageSize",
        "durationParts",
        "attribution",
        "requestId",
        "traceId",
        "status",
        "capabilities",
      ]
      .contains(&k.as_str())
    });
  }
  Ok(input)
}
#[derive(Clone, Debug)]
pub struct Query {
  pub values: BTreeMap<String, String>,
  pub hours: u32,
  pub page: u32,
  pub limit: u32,
  pub sort: String,
  pub order: String,
}
impl Query {
  pub fn parse(mut values: BTreeMap<String, String>) -> AppResult<Self> {
    values.entry("project".into()).or_insert("qadmin".into());
    values
      .entry("environment".into())
      .or_insert("production".into());
    let bounded = |key: &str, default: u32, max: u32| -> AppResult<u32> {
      let n = values
        .get(key)
        .map(|v| v.parse::<u32>())
        .transpose()
        .map_err(|_| invalid("分页或时间参数无效"))?
        .unwrap_or(default);
      if n < 1 || n > max {
        return Err(invalid("分页或时间超出范围"));
      }
      Ok(n)
    };
    let hours = bounded("hours", 24, 4320)?;
    let page = bounded("page", 1, 10000)?;
    let limit = bounded("limit", 50, 1000)?;
    for (key, max) in [
      ("project", 64),
      ("app", 32),
      ("environment", 32),
      ("route", 256),
      ("action", 128),
      ("metric", 32),
      ("release", 128),
      ("device", 16),
      ("browser", 32),
    ] {
      if let Some(v) = values.get(key) {
        text(&json!(v), max, true)?;
      }
    }
    for (key, max) in [
      ("project", 64),
      ("app", 32),
      ("environment", 32),
      ("browser", 32),
    ] {
      if let Some(v) = values.get(key) {
        identifier(&json!(v), max, true)?;
      }
    }
    if let Some(v) = values.get("pageSize") {
      let n = v.parse::<u16>().map_err(|_| invalid("分页大小无效"))?;
      if n > 1000 {
        return Err(invalid("分页大小无效"));
      }
    }
    for (key, allowed) in [
      ("metric", METRICS),
      ("device", &["desktop", "mobile", "tablet", "unknown"][..]),
      ("sampleClass", &["baseline", "diagnostic"][..]),
    ] {
      if let Some(v) = values.get(key).filter(|v| !v.is_empty()) {
        if !allowed.contains(&v.as_str()) {
          return Err(invalid("筛选枚举无效"));
        }
      }
    }
    if let Some(action) = values.get("action") {
      identifier(&json!(action), 128, true)?;
    }
    let sort = values.get("sort").cloned().unwrap_or_default();
    let order = values.get("order").cloned().unwrap_or("desc".into());
    if !["asc", "desc"].contains(&order.as_str()) {
      return Err(invalid("排序方向无效"));
    }
    Ok(Self {
      values,
      hours,
      page,
      limit,
      sort,
      order,
    })
  }
}
pub fn quantile(hist: &[(f64, f64)], fraction: f64, max: f64, metric: &str) -> f64 {
  let mut bins = hist.to_vec();
  bins.sort_by(|a, b| a.0.total_cmp(&b.0));
  let target = (bins.iter().map(|v| v.1).sum::<f64>() * fraction).ceil();
  let mut n = 0.0;
  for (bin, count) in bins {
    n += count;
    if n >= target {
      return max.min(if bin == 0.0 {
        0.0
      } else {
        (1.01f64.powf(bin) - 1.0) / if metric == "CLS" { 1000.0 } else { 1.0 }
      });
    }
  }
  0.0
}
