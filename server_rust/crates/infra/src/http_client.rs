use qadmin_core::http_logger::{self, HttpLogRequest, HttpLogResponse};

// 发送 HTTP 请求并记录到 pretty logger
// 只记录 status + headers + duration（不消费 body，调用方透明）
// 调用方如需记录 body，在读取 body 后自行调 log_http_exchange
// 注意: 此 helper 无法记录响应 body（需要保持 Response 可用），各调用站点应
// 在消费 body 后自行调 log_http_exchange 补充 body 日志（参见各 payment provider）
pub async fn logged_send(
  client: &reqwest::Client,
  request: reqwest::Request,
  label: &str,
) -> reqwest::Result<reqwest::Response> {
  if !http_logger::is_http_log_enabled() {
    return client.execute(request).await;
  }

  let method = request.method().to_string();
  let url = request.url().to_string();
  let req_headers: Vec<(String, String)> = request.headers().iter()
    .map(|(k, v)| (k.to_string(), v.to_str().unwrap_or("<binary>").to_string()))
    .collect();
  let req_body = request.body()
    .and_then(|b| b.as_bytes())
    .map(|bytes| String::from_utf8_lossy(bytes).to_string());

  let start = std::time::Instant::now();
  let response = client.execute(request).await?;
  let duration_ms = start.elapsed().as_millis() as u64;

  let status = response.status().as_u16();
  let res_headers: Vec<(String, String)> = response.headers().iter()
    .map(|(k, v)| (k.to_string(), v.to_str().unwrap_or("<binary>").to_string()))
    .collect();

  http_logger::log_http_exchange(
    &HttpLogRequest { method, url, headers: req_headers, body: req_body },
    &HttpLogResponse { status, headers: res_headers, body: None, duration_ms: Some(duration_ms) },
    label,
  );

  Ok(response)
}
