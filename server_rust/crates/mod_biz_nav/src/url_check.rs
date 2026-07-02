use std::sync::LazyLock;
use std::time::Duration;

use regex::Regex;

// 拦截指向本机/内网/云元数据的 host，防 SSRF（按字面量判断，不做 DNS 解析）
// 对齐 NestJS isBlockedSsrfHost；[人工决策-2026-06-15 11:57:21] 仅字面量黑名单+超时的轻量防护
static IPV4_RE: LazyLock<Regex> =
  LazyLock::new(|| Regex::new(r"^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$").unwrap());

fn is_blocked_ssrf_host(hostname: &str) -> bool {
  let host = hostname.trim_matches(|c| c == '[' || c == ']').to_lowercase();
  if host == "localhost"
    || host == "::1"
    || host.ends_with(".local")
    || host.ends_with(".internal")
  {
    return true;
  }
  let Some(caps) = IPV4_RE.captures(&host) else {
    return false;
  };
  let a: u32 = caps[1].parse().unwrap_or(0);
  let b: u32 = caps[2].parse().unwrap_or(0);
  if a == 0 || a == 127 || a == 10 {
    return true;
  }
  if a == 172 && (16..=31).contains(&b) {
    return true;
  }
  if a == 192 && b == 168 {
    return true;
  }
  if a == 169 && b == 254 {
    return true;
  }
  false
}

// 检查 URL 是否有效（用户输入边界：拦截 SSRF + 5s 超时 + 不跟随重定向）
pub async fn check_url(raw_url: &str) -> bool {
  let Ok(parsed) = url::Url::parse(raw_url) else {
    return false;
  };
  let Some(host) = parsed.host_str() else {
    return false;
  };
  if is_blocked_ssrf_host(host) {
    return false;
  }
  let Ok(client) = reqwest::Client::builder()
    .timeout(Duration::from_secs(5))
    .redirect(reqwest::redirect::Policy::none())
    .build()
  else {
    return false;
  };
  match client.head(raw_url).send().await {
    Ok(resp) => resp.status().is_success(),
    Err(_) => false,
  }
}

// 返回 google favicon 服务地址（对齐 NestJS getFavicon）
pub fn get_favicon(raw_url: &str) -> String {
  match url::Url::parse(raw_url) {
    Ok(parsed) => match parsed.host_str() {
      Some(host) => format!("https://www.google.com/s2/favicons?domain={}&sz=64", host),
      None => String::new(),
    },
    Err(_) => String::new(),
  }
}
