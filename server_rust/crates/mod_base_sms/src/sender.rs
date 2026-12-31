// 短信发送器，对齐 NestJS sms_sender.ts：debug / http / aliyun（ACS3）/ tencent（TC3）
use std::collections::BTreeMap;

use hmac::{Hmac, KeyInit, Mac};
use sha2::{Digest, Sha256};

use crate::entities::sms_channel;

pub struct SendResult {
  pub success: bool,
  pub error: Option<String>,
}

impl SendResult {
  fn ok() -> Self {
    Self { success: true, error: None }
  }
  fn err(msg: impl Into<String>) -> Self {
    Self { success: false, error: Some(msg.into()) }
  }
}

type HmacSha256 = Hmac<Sha256>;

fn sha256_hex(data: &str) -> String {
  let mut h = Sha256::new();
  h.update(data.as_bytes());
  hex::encode(h.finalize())
}

fn hmac256(key: &[u8], data: &str) -> Vec<u8> {
  let mut mac = HmacSha256::new_from_slice(key).expect("hmac key");
  mac.update(data.as_bytes());
  mac.finalize().into_bytes().to_vec()
}

// 阿里云 RPC 风格 percent 编码
fn percent_code(s: &str) -> String {
  urlencoding::encode(s)
    .replace('+', "%20")
    .replace('*', "%2A")
    .replace("%7E", "~")
}

fn strip_order_meta(params: &serde_json::Value) -> serde_json::Value {
  let Some(map) = params.as_object() else { return params.clone() };
  let mut cleaned = serde_json::Map::with_capacity(map.len());
  for (key, value) in map {
    if key == "__orderedKeys" {
      continue;
    }
    cleaned.insert(key.clone(), value.clone());
  }
  serde_json::Value::Object(cleaned)
}

fn ordered_param_keys(params: &serde_json::Map<String, serde_json::Value>) -> Vec<String> {
  if let Some(raw_keys) = params.get("__orderedKeys").and_then(|value| value.as_array()) {
    let keys: Vec<String> = raw_keys
      .iter()
      .filter_map(|value| value.as_str())
      .filter(|key| *key != "__orderedKeys" && params.contains_key(*key))
      .map(ToOwned::to_owned)
      .collect();
    if !keys.is_empty() {
      return keys;
    }
  }
  params.keys().filter(|key| key.as_str() != "__orderedKeys").cloned().collect()
}

// 按模板编码构造发送器并发送
pub async fn send(channel: &sms_channel::Model, mobile: &str, content: &str, api_template_id: &str, params: &serde_json::Value) -> SendResult {
  match channel.code.as_str() {
    "debug" => {
      tracing::debug!("[SMS-DEBUG] -> {mobile}: {content}");
      SendResult::ok()
    }
    "http" => send_http(channel, mobile, content, api_template_id, params).await,
    "aliyun" => send_aliyun(channel, mobile, api_template_id, params).await,
    "tencent" => send_tencent(channel, mobile, api_template_id, params).await,
    other => SendResult::err(format!("短信渠道[{other}]暂未实现，请使用 debug/http/aliyun/tencent 或扩展 sender")),
  }
}

fn http_client() -> Result<reqwest::Client, String> {
  reqwest::Client::builder()
    .timeout(std::time::Duration::from_secs(10))
    .build()
    .map_err(|e| e.to_string())
}

async fn send_http(channel: &sms_channel::Model, mobile: &str, content: &str, api_template_id: &str, params: &serde_json::Value) -> SendResult {
  if channel.api_url.is_empty() {
    return SendResult::err("http 渠道未配置网关地址");
  }
  let client = match http_client() {
    Ok(c) => c,
    Err(e) => return SendResult::err(e),
  };
  let body = serde_json::json!({
    "mobile": mobile, "content": content, "signature": channel.signature,
    "apiKey": channel.api_key, "apiTemplateId": api_template_id, "params": strip_order_meta(params),
  });
  let req = match client.post(&channel.api_url).json(&body).build() {
    Ok(r) => r,
    Err(e) => return SendResult::err(e.to_string()),
  };
  match qadmin_infra::http_client::logged_send(&client, req, "SMS-http").await {
    Ok(res) if res.status().is_success() => SendResult::ok(),
    Ok(res) => SendResult::err(format!("网关返回 {}", res.status().as_u16())),
    Err(e) => SendResult::err(e.to_string()),
  }
}

async fn send_aliyun(channel: &sms_channel::Model, mobile: &str, api_template_id: &str, params: &serde_json::Value) -> SendResult {
  if channel.api_key.is_empty() || channel.api_secret.is_empty() {
    return SendResult::err("aliyun 渠道未配置 apiKey/apiSecret");
  }
  if channel.signature.is_empty() {
    return SendResult::err("aliyun 渠道未配置短信签名");
  }
  // 业务参数（key 升序）
  let mut query: BTreeMap<&str, String> = BTreeMap::new();
  query.insert("PhoneNumbers", mobile.to_string());
  query.insert("SignName", channel.signature.clone());
  query.insert("TemplateCode", api_template_id.to_string());
  query.insert("TemplateParam", strip_order_meta(params).to_string());
  let canonical_query = query.iter().map(|(k, v)| format!("{}={}", percent_code(k), percent_code(v))).collect::<Vec<_>>().join("&");
  let hashed_payload = sha256_hex("");
  let date = now_iso8601();
  let nonce = uuid::Uuid::new_v4().to_string();
  let mut headers: BTreeMap<&str, String> = BTreeMap::new();
  headers.insert("host", "dysmsapi.aliyuncs.com".into());
  headers.insert("x-acs-version", "2017-05-25".into());
  headers.insert("x-acs-action", "SendSms".into());
  headers.insert("x-acs-date", date.clone());
  headers.insert("x-acs-signature-nonce", nonce);
  headers.insert("x-acs-content-sha256", hashed_payload.clone());
  let canonical_headers: String = headers.iter().map(|(k, v)| format!("{}:{}\n", k, v.trim())).collect();
  let signed_headers = headers.keys().cloned().collect::<Vec<_>>().join(";");
  let canonical_request = format!("POST\n/\n{canonical_query}\n{canonical_headers}\n{signed_headers}\n{hashed_payload}");
  let string_to_sign = format!("ACS3-HMAC-SHA256\n{}", sha256_hex(&canonical_request));
  let signature = hex::encode(hmac256(channel.api_secret.as_bytes(), &string_to_sign));
  let authorization = format!("ACS3-HMAC-SHA256 Credential={}, SignedHeaders={}, Signature={}", channel.api_key, signed_headers, signature);

  let client = match http_client() {
    Ok(c) => c,
    Err(e) => return SendResult::err(e),
  };
  let url = format!("https://dysmsapi.aliyuncs.com/?{canonical_query}");
  let mut req = client.post(&url).header("Authorization", authorization);
  for (k, v) in &headers {
    req = req.header(*k, v);
  }
  let built = match req.body("").build() {
    Ok(r) => r,
    Err(e) => return SendResult::err(e.to_string()),
  };
  match qadmin_infra::http_client::logged_send(&client, built, "SMS-aliyun").await {
    Ok(res) => {
      let status = res.status().as_u16();
      let data: serde_json::Value = res.json().await.unwrap_or_default();
      let code = data.get("Code").and_then(|v| v.as_str()).unwrap_or("");
      if code == "OK" {
        return SendResult::ok();
      }
      let msg = data.get("Message").and_then(|v| v.as_str()).unwrap_or("阿里云短信发送失败");
      let code = if code.is_empty() { status.to_string() } else { code.to_string() };
      SendResult::err(format!("{code}: {msg}"))
    }
    Err(e) => SendResult::err(e.to_string()),
  }
}

async fn send_tencent(channel: &sms_channel::Model, mobile: &str, api_template_id: &str, params: &serde_json::Value) -> SendResult {
  let fields: Vec<&str> = channel.api_key.split_whitespace().collect();
  if fields.len() < 2 {
    return SendResult::err(r#"tencent 渠道 apiKey 需配置为 "secretId sdkAppId""#);
  }
  let (secret_id, sdk_app_id) = (fields[0], fields[1]);
  if channel.api_secret.is_empty() {
    return SendResult::err("tencent 渠道未配置 apiSecret");
  }
  let action = "SendSms";
  let param_set: Vec<String> = match params {
    serde_json::Value::Object(map) => ordered_param_keys(map)
      .iter()
      .filter_map(|key| map.get(key))
      .map(value_to_string)
      .collect(),
    _ => vec![],
  };
  let body = serde_json::json!({
    "PhoneNumberSet": [mobile],
    "SmsSdkAppId": sdk_app_id,
    "SignName": channel.signature,
    "TemplateId": api_template_id,
    "TemplateParamSet": param_set,
  });
  let body_json = body.to_string();
  let (timestamp, date) = now_unix_and_date();
  let canonical_headers = format!("content-type:application/json; charset=utf-8\nhost:sms.tencentcloudapi.com\nx-tc-action:{}\n", action.to_lowercase());
  let signed_headers = "content-type;host;x-tc-action";
  let canonical_request = format!("POST\n/\n\n{canonical_headers}\n{signed_headers}\n{}", sha256_hex(&body_json));
  let credential_scope = format!("{date}/sms/tc3_request");
  let string_to_sign = format!("TC3-HMAC-SHA256\n{timestamp}\n{credential_scope}\n{}", sha256_hex(&canonical_request));
  let secret_date = hmac256(format!("TC3{}", channel.api_secret).as_bytes(), &date);
  let secret_service = hmac256(&secret_date, "sms");
  let secret_signing = hmac256(&secret_service, "tc3_request");
  let signature = hex::encode(hmac256(&secret_signing, &string_to_sign));
  let authorization = format!("TC3-HMAC-SHA256 Credential={secret_id}/{credential_scope}, SignedHeaders={signed_headers}, Signature={signature}");

  let client = match http_client() {
    Ok(c) => c,
    Err(e) => return SendResult::err(e),
  };
  let built = client
    .post("https://sms.tencentcloudapi.com")
    .header("Content-Type", "application/json; charset=utf-8")
    .header("Host", "sms.tencentcloudapi.com")
    .header("X-TC-Action", action)
    .header("X-TC-Timestamp", timestamp.to_string())
    .header("X-TC-Version", "2021-01-11")
    .header("X-TC-Region", "ap-guangzhou")
    .header("Authorization", authorization)
    .body(body_json)
    .build();
  let built = match built {
    Ok(r) => r,
    Err(e) => return SendResult::err(e.to_string()),
  };
  let res = qadmin_infra::http_client::logged_send(&client, built, "SMS-tencent").await;
  match res {
    Ok(r) => {
      let data: serde_json::Value = r.json().await.unwrap_or_default();
      let response = &data["Response"];
      if let Some(err) = response.get("Error") {
        let code = err.get("Code").and_then(|v| v.as_str()).unwrap_or("");
        let msg = err.get("Message").and_then(|v| v.as_str()).unwrap_or("");
        return SendResult::err(format!("{code}: {msg}"));
      }
      if let Some(st) = response.get("SendStatusSet").and_then(|v| v.as_array()).and_then(|a| a.first()) {
        let code = st.get("Code").and_then(|v| v.as_str()).unwrap_or("");
        if code == "Ok" {
          return SendResult::ok();
        }
        let msg = st.get("Message").and_then(|v| v.as_str()).unwrap_or("");
        return SendResult::err(format!("{code}: {msg}"));
      }
      SendResult::err("腾讯云短信发送失败")
    }
    Err(e) => SendResult::err(e.to_string()),
  }
}

fn value_to_string(v: &serde_json::Value) -> String {
  match v {
    serde_json::Value::String(s) => s.clone(),
    other => other.to_string(),
  }
}

// ISO8601（秒级，UTC，对齐 NestJS new Date().toISOString() 去毫秒）
fn now_iso8601() -> String {
  qadmin_core::time_utils::now_utc().format("%Y-%m-%dT%H:%M:%SZ").to_string()
}

// 返回 (unix 秒, yyyy-mm-dd)
fn now_unix_and_date() -> (i64, String) {
  let now = qadmin_core::time_utils::now_utc();
  (now.and_utc().timestamp(), now.format("%Y-%m-%d").to_string())
}
