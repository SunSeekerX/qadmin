// SSRF 防护公共模块：
// 1. 拦截私网、回环、链路本地、CGNAT、文档/保留、组播及云元数据网段（含 IPv4-mapped IPv6 与 fd00:ec2::254）
// 2. 异步解析目标全部 A/AAAA 记录并全量校验，任一命中即拒绝
// 3. 返回已验证 SocketAddr 列表，供 reqwest::ClientBuilder::resolve_to_addrs 在连接期 pin，防 DNS Rebinding

use std::net::{IpAddr, Ipv4Addr, Ipv6Addr, SocketAddr};

// 判断 IPv4 地址是否位于禁止访问网段
pub fn is_blocked_ipv4(ip: Ipv4Addr) -> bool {
  let [a, b, c, _] = ip.octets();
  a == 0 // 0.0.0.0/8 unspecified
    || a == 10 // 10.0.0.0/8 RFC 1918
    || (a == 100 && (64..=127).contains(&b)) // 100.64.0.0/10 CGNAT
    || a == 127 // 127.0.0.0/8 loopback
    || (a == 169 && b == 254) // 169.254.0.0/16 link-local / cloud IMDS
    || (a == 172 && (16..=31).contains(&b)) // 172.16.0.0/12 RFC 1918
    || (a == 192 && b == 0 && c == 0) // 192.0.0.0/24 IETF protocol assignments
    || (a == 192 && b == 0 && c == 2) // 192.0.2.0/24 TEST-NET-1
    || (a == 192 && b == 168) // 192.168.0.0/16 RFC 1918
    || (a == 198 && (b == 18 || b == 19)) // 198.18.0.0/15 benchmarking
    || (a == 198 && b == 51 && c == 100) // 198.51.100.0/24 TEST-NET-2
    || (a == 203 && b == 0 && c == 113) // 203.0.113.0/24 TEST-NET-3
    || a >= 224 // 224.0.0.0/4 multicast + 240.0.0.0/4 reserved & broadcast
}

// 判断 IPv6 地址是否位于禁止访问网段（含 IPv4-mapped IPv6 解包校验与 AWS fd00:ec2::254）
pub fn is_blocked_ipv6(ip: Ipv6Addr) -> bool {
  if let Some(v4) = ip.to_ipv4_mapped() {
    return is_blocked_ipv4(v4);
  }
  let seg = ip.segments();
  ip.is_unspecified() // ::/128
    || ip.is_loopback() // ::1/128
    || ip.is_multicast() // ff00::/8
    || (seg[0] & 0xfe00) == 0xfc00 // fc00::/7 ULA (含 fd00:ec2::254)
    || (seg[0] & 0xffc0) == 0xfe80 // fe80::/10 link-local
    || (seg[0] & 0xffc0) == 0xfec0 // fec0::/10 deprecated site-local
    || (seg[0] == 0x2001 && seg[1] == 0x0db8) // 2001:db8::/32 documentation
    || (seg[0] == 0x0100 && seg[1] == 0 && seg[2] == 0 && seg[3] == 0) // 100::/64 discard-only
    || (seg[0] == 0x0064 && seg[1] == 0xff9b && seg[2] == 0 && seg[3] == 0 && seg[4] == 0 && seg[5] == 0) // 64:ff9b::/96 NAT64
    || (seg[0] == 0x0064 && seg[1] == 0xff9b && seg[2] == 0x0001) // 64:ff9b:1::/48 NAT64 local-use
}

pub fn is_blocked_ip(ip: IpAddr) -> bool {
  match ip {
    IpAddr::V4(v4) => is_blocked_ipv4(v4),
    IpAddr::V6(v6) => is_blocked_ipv6(v6),
  }
}

// 归一化主机名（去空白、去 IPv6 方括号、去尾点）并拦截非法字符
pub fn clean_host(raw: &str) -> Result<String, String> {
  let host = raw
    .trim()
    .trim_start_matches('[')
    .trim_end_matches(']')
    .trim_end_matches('.');
  if host.is_empty() {
    return Err("SSRF blocked: empty host".into());
  }
  if host
    .chars()
    .any(|c| c.is_whitespace() || matches!(c, '/' | '?' | '#' | '@' | '\\' | '%'))
  {
    return Err(format!("SSRF blocked: invalid host {raw}"));
  }
  Ok(host.to_string())
}

// 字面量层面拦截 localhost、内网保留顶级域以及私网/回环 IP 字面量
pub fn is_blocked_hostname(raw: &str) -> bool {
  let Ok(host) = clean_host(raw) else {
    return true;
  };
  let lower = host.to_lowercase();
  if lower == "localhost"
    || lower.ends_with(".localhost")
    || lower.ends_with(".local")
    || lower.ends_with(".internal")
  {
    return true;
  }
  if let Ok(ip) = host.parse::<IpAddr>() {
    return is_blocked_ip(ip);
  }
  false
}

// 解析目标全部 DNS 记录（A/AAAA）并校验全部 IP 非私网/元数据，返回可供 resolve_to_addrs 固定的地址列表
pub async fn resolve_and_validate_host(raw_host: &str, port: u16) -> Result<(String, Vec<SocketAddr>), String> {
  if port == 0 {
    return Err("SSRF blocked: invalid port 0".into());
  }
  let host = clean_host(raw_host)?;
  if is_blocked_hostname(&host) {
    return Err(format!("SSRF blocked: {host}"));
  }
  if let Ok(ip) = host.parse::<IpAddr>() {
    if is_blocked_ip(ip) {
      return Err(format!("SSRF blocked: {ip}"));
    }
    return Ok((host, vec![SocketAddr::new(ip, port)]));
  }

  let resolved: Vec<SocketAddr> = tokio::net::lookup_host((host.as_str(), port))
    .await
    .map_err(|_| format!("SSRF blocked: DNS resolve failed for {host}"))?
    .collect();

  if resolved.is_empty() {
    return Err(format!("SSRF blocked: DNS resolve returned empty for {host}"));
  }
  for addr in &resolved {
    if is_blocked_ip(addr.ip()) {
      return Err(format!(
        "SSRF blocked: {host} resolved to private/reserved IP {}",
        addr.ip()
      ));
    }
  }
  Ok((host, resolved))
}

#[cfg(test)]
mod tests {
  use super::*;

  #[test]
  fn blocks_private_loopback_link_local_metadata_and_mapped_ips() {
    let blocked = [
      "0.0.0.0",
      "10.0.0.1",
      "100.64.0.1",
      "127.0.0.1",
      "169.254.169.254",
      "172.16.0.1",
      "172.31.255.254",
      "192.168.1.1",
      "224.0.0.1",
      "240.0.0.1",
      "::",
      "::1",
      "fe80::1",
      "fc00::1",
      "fd00:ec2::254",
      "::ffff:127.0.0.1",
      "::ffff:169.254.169.254",
      "64:ff9b::169.254.169.254",
    ];
    for s in blocked {
      let ip: IpAddr = s.parse().unwrap();
      assert!(is_blocked_ip(ip), "expected blocked: {s}");
    }
  }

  #[test]
  fn allows_public_ips() {
    for s in ["1.1.1.1", "8.8.8.8", "93.184.216.34", "2606:4700:4700::1111"] {
      let ip: IpAddr = s.parse().unwrap();
      assert!(!is_blocked_ip(ip), "expected allowed: {s}");
    }
  }

  #[test]
  fn blocks_internal_hostnames_and_injection() {
    for h in [
      "",
      "localhost",
      "sub.localhost",
      "printer.local",
      "metadata.google.internal",
      "[::1]",
      "[fd00:ec2::254]",
      "example.com@127.0.0.1",
      "example.com/foo",
    ] {
      assert!(is_blocked_hostname(h), "expected blocked host: {h}");
    }
    assert!(!is_blocked_hostname("example.com"));
  }
}
