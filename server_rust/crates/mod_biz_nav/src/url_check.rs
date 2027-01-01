use std::net::IpAddr;
use std::time::Duration;

use qadmin_core::ssrf_guard;

// 判断 HEAD 探测响应码是否代表站点可达（对齐 NestJS ssrfSafeProbe：2xx/3xx 及 405/501）
fn is_reachable_probe_status(status: u16) -> bool {
  (200..400).contains(&status) || status == 405 || status == 501
}

// 检查 URL 是否有效（完整 SSRF 防护：http/https 白名单 + DNS 全量 A/AAAA 校验 + resolve_to_addrs 连接期 pin + 禁重定向 + 5s 超时）
pub async fn check_url(raw_url: &str) -> bool {
  let Ok(parsed) = url::Url::parse(raw_url.trim()) else {
    return false;
  };
  let scheme = parsed.scheme();
  if scheme != "http" && scheme != "https" {
    return false;
  }
  let Some(host) = parsed.host_str() else {
    return false;
  };
  let Some(port) = parsed.port_or_known_default() else {
    return false;
  };
  let Ok((clean_host, addrs)) = ssrf_guard::resolve_and_validate_host(host, port).await else {
    return false;
  };

  let mut builder = reqwest::Client::builder()
    .timeout(Duration::from_secs(5))
    .redirect(reqwest::redirect::Policy::none())
    .no_proxy();
  if clean_host.parse::<IpAddr>().is_err() {
    builder = builder.resolve_to_addrs(&clean_host, &addrs);
  }
  let Ok(client) = builder.build() else {
    return false;
  };
  match client.head(parsed.as_str()).send().await {
    Ok(resp) => is_reachable_probe_status(resp.status().as_u16()),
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

#[cfg(test)]
mod tests {
  use super::is_reachable_probe_status;

  #[test]
  fn probe_status_allows_2xx_3xx_405_501() {
    for code in [200, 204, 301, 302, 307, 308, 405, 501] {
      assert!(is_reachable_probe_status(code), "status {code} should be reachable");
    }
    for code in [0, 199, 400, 401, 403, 404, 500, 502, 503] {
      assert!(!is_reachable_probe_status(code), "status {code} should be unreachable");
    }
  }
}
