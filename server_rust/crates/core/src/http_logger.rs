use std::sync::OnceLock;

use crate::colors;

// ========== 类型 ==========

pub struct HttpLogRequest {
  pub method: String,
  pub url: String,
  pub headers: Vec<(String, String)>,
  pub body: Option<String>,
}

pub struct HttpLogResponse {
  pub status: u16,
  pub headers: Vec<(String, String)>,
  pub body: Option<String>,
  pub duration_ms: Option<u64>,
}

// ========== 风格 ==========

#[derive(Clone, Copy, PartialEq)]
enum LogStyle { Httpie, Bordered }

static IS_DEV: OnceLock<bool> = OnceLock::new();
static HTTP_LOG_STYLE: OnceLock<String> = OnceLock::new();

pub fn init(is_dev: bool) {
  let _ = IS_DEV.set(is_dev);
  let _ = HTTP_LOG_STYLE.set(
    std::env::var("HTTP_LOG_STYLE").unwrap_or_default(),
  );
}

fn get_active_style() -> Option<LogStyle> {
  let style = HTTP_LOG_STYLE.get().map(|s| s.as_str()).unwrap_or("");
  match style {
    "off" => None,
    "httpie" => Some(LogStyle::Httpie),
    "bordered" => Some(LogStyle::Bordered),
    _ => {
      if *IS_DEV.get().unwrap_or(&false) { Some(LogStyle::Httpie) } else { None }
    }
  }
}

pub fn is_http_log_enabled() -> bool { get_active_style().is_some() }

// ========== Body 格式化 ==========

fn format_body(body: &Option<String>) -> String {
  match body {
    None => String::new(),
    Some(s) if s.is_empty() => String::new(),
    Some(s) => {
      if let Ok(val) = serde_json::from_str::<serde_json::Value>(s) {
        serde_json::to_string_pretty(&val).unwrap_or_else(|_| s.clone())
      } else {
        s.clone()
      }
    }
  }
}

fn truncate_body(formatted: &str) -> &str {
  if *IS_DEV.get().unwrap_or(&false) {
    return formatted;
  }
  if formatted.len() <= 200 {
    formatted
  } else {
    &formatted[..200]
  }
}

// ========== 颜色工具 ==========

fn color_method(method: &str) -> String {
  let c = colors::color_method(method);
  if c.is_empty() { return method.to_string(); }
  format!("{c}{method}{}", colors::RESET)
}

fn color_status(status: u16) -> String {
  let c = colors::color_status(status);
  format!("{c}{status}{}", colors::RESET)
}

fn color_duration(ms: u64) -> String {
  let c = colors::color_duration(ms);
  format!("{c}{ms}ms{}", colors::RESET)
}

fn color_header(key: &str, value: &str) -> String {
  format!("{}{key}{}: {value}", colors::CYAN, colors::RESET)
}

fn dim(s: &str) -> String {
  format!("{}{s}{}", colors::GRAY, colors::RESET)
}

fn bold_cyan(s: &str) -> String {
  format!("{}{}{s}{}", colors::BOLD, colors::CYAN, colors::RESET)
}

// ========== httpie 格式 ==========

fn format_httpie(label: &str, req: &HttpLogRequest, res: &HttpLogResponse) -> String {
  let mut lines = Vec::new();
  let separator = dim(&"\u{2500}".repeat(40));
  lines.push(format!("{} {separator}", bold_cyan(&format!("[{label}]"))));

  // 请求行: 从 URL 提取 path 和 host
  let (path, host) = parse_url_parts(&req.url);
  lines.push(format!("{} {} {}", color_method(&req.method), path, dim("HTTP/1.1")));
  if !host.is_empty() {
    lines.push(color_header("Host", &host));
  }

  for (key, value) in &req.headers {
    if key.eq_ignore_ascii_case("host") { continue; }
    lines.push(color_header(key, value));
  }

  let req_body = format_body(&req.body);
  if !req_body.is_empty() {
    lines.push(String::new());
    lines.push(truncate_body(&req_body).to_string());
  }

  lines.push(String::new());

  // 响应行
  let status_text = http_status_text(res.status);
  let duration = match res.duration_ms {
    Some(ms) => format!(" ({})", color_duration(ms)),
    None => String::new(),
  };
  lines.push(format!("{} {} {status_text}{duration}", dim("HTTP/1.1"), color_status(res.status)));

  for (key, value) in &res.headers {
    lines.push(color_header(key, value));
  }

  let res_body = format_body(&res.body);
  if !res_body.is_empty() {
    lines.push(String::new());
    lines.push(truncate_body(&res_body).to_string());
  }

  lines.join("\n") + "\n"
}

// ========== bordered 格式 ==========

fn format_bordered(label: &str, req: &HttpLogRequest, res: &HttpLogResponse) -> String {
  let mut lines = Vec::new();
  let bar = dim(&"\u{2500}".repeat(40));
  let pipe = dim("\u{2502}");

  lines.push(format!(
    "{} {} {} {bar}",
    bold_cyan(&format!("[{label}]")),
    dim("\u{250c}\u{2500}"),
    format!("{}REQUEST{}", colors::BOLD, colors::RESET),
  ));
  lines.push(format!("{pipe} {} {}", color_method(&req.method), req.url));

  for (key, value) in &req.headers {
    lines.push(format!("{pipe} {}", color_header(key, value)));
  }

  let req_body = format_body(&req.body);
  if !req_body.is_empty() {
    for line in truncate_body(&req_body).lines() {
      lines.push(format!("{pipe} {line}"));
    }
  }

  let duration = match res.duration_ms {
    Some(ms) => format!(" ({})", color_duration(ms)),
    None => String::new(),
  };
  lines.push(format!(
    "{} {} {}{duration} {bar}",
    dim("\u{251c}\u{2500}"),
    format!("{}RESPONSE{}", colors::BOLD, colors::RESET),
    color_status(res.status),
  ));

  for (key, value) in &res.headers {
    lines.push(format!("{pipe} {}", color_header(key, value)));
  }

  let res_body = format_body(&res.body);
  if !res_body.is_empty() {
    for line in truncate_body(&res_body).lines() {
      lines.push(format!("{pipe} {line}"));
    }
  }

  lines.push(format!("{}{bar}", dim("\u{2514}")));
  lines.join("\n") + "\n"
}

fn parse_url_parts(raw: &str) -> (String, String) {
  // 简单解析，不依赖 url crate
  if let Some(rest) = raw.strip_prefix("http://").or_else(|| raw.strip_prefix("https://")) {
    let (host_and_path, _) = rest.split_once('#').unwrap_or((rest, ""));
    if let Some(slash_pos) = host_and_path.find('/') {
      let host = &host_and_path[..slash_pos];
      let path = &host_and_path[slash_pos..];
      return (path.to_string(), host.to_string());
    }
    return ("/".to_string(), host_and_path.to_string());
  }
  (raw.to_string(), String::new())
}

fn http_status_text(status: u16) -> &'static str {
  match status {
    200 => "OK", 201 => "Created", 204 => "No Content",
    301 => "Moved Permanently", 302 => "Found", 304 => "Not Modified",
    400 => "Bad Request", 401 => "Unauthorized", 403 => "Forbidden", 404 => "Not Found",
    408 => "Request Timeout", 423 => "Locked", 429 => "Too Many Requests",
    500 => "Internal Server Error", 502 => "Bad Gateway", 503 => "Service Unavailable", 504 => "Gateway Timeout",
    _ => "",
  }
}

// ========== 核心导出 ==========

pub fn log_http_exchange(req: &HttpLogRequest, res: &HttpLogResponse, label: &str) {
  let style = match get_active_style() {
    Some(s) => s,
    None => return,
  };
  let formatted = if style == LogStyle::Httpie {
    format_httpie(label, req, res)
  } else {
    format_bordered(label, req, res)
  };
  eprint!("{formatted}");
}
