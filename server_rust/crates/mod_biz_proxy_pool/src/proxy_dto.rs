// 代理池模块 DTO
// 对标 NestJS: server/src/modules_biz/proxy_pool/proxy.dto.ts

use serde::{Deserialize, Serialize};
use validator::Validate;

use qadmin_core::pagination::PaginationParams;

// ========== 代理 CRUD ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct QueryProxyParams {
  #[serde(flatten)]
  pub pagination: PaginationParams,
  pub name: Option<String>,
  pub status: Option<i8>,
  pub is_healthy: Option<i8>,
  pub group_id: Option<i32>,
}

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateProxyBody {
  #[validate(length(min = 1, max = 100, message = "代理名称长度应为1-100"))]
  pub name: String,
  #[validate(length(min = 1, max = 500, message = "代理地址长度应为1-500"))]
  pub url: String,
  pub base_weight: Option<i32>, // 基础权重 (0-100)，不指定则按 tier 默认值
  pub tier: Option<i8>,         // 代理等级 (1=金牌 2=银牌 3=铜牌)，默认 3
  #[serde(default, deserialize_with = "deserialize_nullable_value")]
  pub transport_config: Option<Option<serde_json::Value>>,
  // 到期回退（[人工决策-2026-06-14] 对齐 NestJS CreateProxyDto；expires_at/backup_proxy_id 可空，缺省=不设置）
  #[serde(default, deserialize_with = "deserialize_nullable_string")]
  pub expires_at: Option<Option<String>>, // 业务时区时间字符串(null=清除)
  pub fallback_mode: Option<String>,       // none/direct/proxy
  #[serde(default, deserialize_with = "deserialize_nullable_i32")]
  pub backup_proxy_id: Option<Option<i32>>, // null=清除
  pub expiry_warn_days: Option<i32>,
  pub remark: Option<String>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct UpdateProxyBody {
  pub name: Option<String>,
  pub url: Option<String>,
  pub status: Option<i8>,
  pub base_weight: Option<i32>,
  pub tier: Option<i8>,
  #[serde(default, deserialize_with = "deserialize_nullable_value")]
  pub transport_config: Option<Option<serde_json::Value>>,
  // 到期回退（[人工决策-2026-06-14] 对齐 NestJS UpdateProxyDto；expires_at/backup_proxy_id 置 null 表清除）
  #[serde(default, deserialize_with = "deserialize_nullable_string")]
  pub expires_at: Option<Option<String>>,
  pub fallback_mode: Option<String>,
  #[serde(default, deserialize_with = "deserialize_nullable_i32")]
  pub backup_proxy_id: Option<Option<i32>>,
  pub expiry_warn_days: Option<i32>,
  pub remark: Option<String>,
}

// ========== 批量操作 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct BatchCreateProxyBody {
  pub items: Vec<BatchCreateItem>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct BatchCreateItem {
  pub name: String,
  pub url: String,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct BatchCreateResult {
  pub message: String,
  pub created: usize,
  pub failed: usize,
  pub created_ids: Vec<i32>,
  pub errors: Vec<BatchCreateError>,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct BatchCreateError {
  pub index: usize,
  pub url: String,
  pub reason: String,
}

// ========== 分组 ==========

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateProxyGroupBody {
  #[validate(length(min = 1, max = 100, message = "分组名称长度应为1-100"))]
  pub name: String,
  pub description: Option<String>,
  pub status: Option<i8>,
  pub sort: Option<i32>,
  #[serde(default, deserialize_with = "deserialize_nullable_value")]
  pub transport_config: Option<Option<serde_json::Value>>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct UpdateProxyGroupBody {
  pub name: Option<String>,
  pub description: Option<String>,
  pub status: Option<i8>,
  pub sort: Option<i32>,
  #[serde(default, deserialize_with = "deserialize_nullable_value")]
  pub transport_config: Option<Option<serde_json::Value>>,
}

// ========== 健康检查配置 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct UpdateHealthCheckConfigBody {
  pub cron_enabled: Option<bool>,
}

// ========== 代理分组关联 ==========

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SetProxyGroupsBody {
  pub group_ids: Vec<i32>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct BatchProxyIdsBody {
  pub proxy_ids: Vec<i32>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct BatchCheckUrlsBody {
  pub urls: Vec<String>,
}

// ========== 响应结构 ==========

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct InitDataResult {
  pub proxies: ProxiesData,
  pub groups: GroupsData,
  pub proxy_groups: std::collections::HashMap<String, Vec<i32>>,
  pub health_check_config: HealthCheckConfig,
  pub transport_config: serde_json::Value,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ProxiesData {
  pub rows: Vec<crate::entities::biz_proxy::Model>,
  pub total: usize,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct GroupsData {
  pub rows: Vec<crate::entities::biz_proxy_group::Model>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct HealthCheckConfig {
  pub cron_enabled: bool,
}

impl Default for HealthCheckConfig {
  fn default() -> Self {
    Self { cron_enabled: true }
  }
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct HealthCheckResult {
  pub healthy: bool,
  pub latency_ms: u64,
  pub status_code: Option<u16>,
  pub error: Option<String>,
  pub request: Option<HealthCheckRequest>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct HealthCheckRequest {
  pub url: String,
  pub method: String,
  pub proxy: String,
}

#[derive(Debug, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct HealthHistoryEntry {
  pub time: String,
  pub healthy: bool,
  pub latency_ms: u64,
  pub status_code: Option<u16>,
  pub error: Option<String>,
  pub request: Option<HealthCheckRequest>,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct QualityCheckResult {
  pub proxy_id: i32,
  pub score: i32,
  pub grade: String,
  pub summary: String,
  pub exit_ip: String,
  pub exit_region: String,
  pub base_latency_ms: u64,
  pub checked_at: u64,
  pub items: Vec<QualityCheckItem>,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct QualityCheckItem {
  pub target: String,
  pub status: String, // pass / warn / fail
  pub http_status: Option<u16>,
  pub latency_ms: u64,
  pub message: String,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct BatchCheckUrlResult {
  pub url: String,
  pub healthy: bool,
  pub latency_ms: u64,
  pub error: Option<String>,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct BatchCheckUrlsResult {
  pub results: Vec<BatchCheckUrlResult>,
  pub truncated: bool,
  pub total: usize,
  pub checked: usize,
}

// ========== 压测 ==========

#[derive(Debug, Clone, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct StressTestRequestBody {
  #[serde(default)]
  pub proxy_id: Option<i32>,
  pub target_url: Option<String>,
  pub method: Option<String>,
  pub mode: Option<String>,
  pub concurrency: Option<u32>,
  pub total_count: Option<u32>,
  pub duration_sec: Option<u32>,
  pub timeout_sec: Option<u64>,
  pub steps: Option<Vec<u32>>,
  pub step_seconds: Option<u32>,
  pub bandwidth_url: Option<String>,
  pub bandwidth_samples: Option<u32>,
  pub error_threshold: Option<f64>,
  pub latency_threshold: Option<u64>,
  pub socks_samples: Option<u32>,
  pub keep_alive_sec: Option<u32>,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct StressStartResult {
  pub task_id: String,
  pub ticket: String,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct PresetTarget {
  pub id: &'static str,
  pub label: &'static str,
  pub url: &'static str,
  pub method: &'static str,
}

fn deserialize_nullable_value<'de, D>(deserializer: D) -> Result<Option<Option<serde_json::Value>>, D::Error>
where
  D: serde::Deserializer<'de>,
{
  Option::<serde_json::Value>::deserialize(deserializer).map(Some)
}

fn deserialize_nullable_string<'de, D>(deserializer: D) -> Result<Option<Option<String>>, D::Error>
where
  D: serde::Deserializer<'de>,
{
  Option::<String>::deserialize(deserializer).map(Some)
}

fn deserialize_nullable_i32<'de, D>(deserializer: D) -> Result<Option<Option<i32>>, D::Error>
where
  D: serde::Deserializer<'de>,
{
  Option::<i32>::deserialize(deserializer).map(Some)
}

// TLS 指纹配置文件 DTO

// ========== TLS Profile CRUD ==========

#[derive(Debug, Deserialize, Validate)]
#[serde(rename_all = "camelCase")]
pub struct CreateTlsProfileBody {
  #[validate(length(min = 1, max = 100, message = "名称长度应为1-100"))]
  pub name: String,
  pub description: Option<String>,
  pub ciphers: Option<String>,
  pub ecdh_curve: Option<String>,
  pub sigalgs: Option<String>,
  pub alpn_protocols: Option<serde_json::Value>,
  pub min_version: Option<String>,
  pub max_version: Option<String>,
  pub enable_grease: Option<i8>,
  pub cipher_suites_raw: Option<Vec<u16>>,
  pub curves_raw: Option<Vec<u16>>,
  pub point_formats: Option<Vec<u16>>,
  pub signature_algs_raw: Option<Vec<u16>>,
  pub supported_versions: Option<Vec<u16>>,
  pub key_share_groups: Option<Vec<u16>>,
  pub psk_modes: Option<Vec<u16>>,
  pub extensions: Option<Vec<u16>>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct UpdateTlsProfileBody {
  pub name: Option<String>,
  #[serde(default, deserialize_with = "deserialize_nullable_string")]
  pub description: Option<Option<String>>,
  #[serde(default, deserialize_with = "deserialize_nullable_string")]
  pub ciphers: Option<Option<String>>,
  #[serde(default, deserialize_with = "deserialize_nullable_string")]
  pub ecdh_curve: Option<Option<String>>,
  #[serde(default, deserialize_with = "deserialize_nullable_string")]
  pub sigalgs: Option<Option<String>>,
  #[serde(default, deserialize_with = "deserialize_nullable_json")]
  pub alpn_protocols: Option<Option<serde_json::Value>>,
  #[serde(default, deserialize_with = "deserialize_nullable_string")]
  pub min_version: Option<Option<String>>,
  #[serde(default, deserialize_with = "deserialize_nullable_string")]
  pub max_version: Option<Option<String>>,
  pub enable_grease: Option<i8>,
  #[serde(default, deserialize_with = "deserialize_nullable_u16_vec")]
  pub cipher_suites_raw: Option<Option<Vec<u16>>>,
  #[serde(default, deserialize_with = "deserialize_nullable_u16_vec")]
  pub curves_raw: Option<Option<Vec<u16>>>,
  #[serde(default, deserialize_with = "deserialize_nullable_u16_vec")]
  pub point_formats: Option<Option<Vec<u16>>>,
  #[serde(default, deserialize_with = "deserialize_nullable_u16_vec")]
  pub signature_algs_raw: Option<Option<Vec<u16>>>,
  #[serde(default, deserialize_with = "deserialize_nullable_u16_vec")]
  pub supported_versions: Option<Option<Vec<u16>>>,
  #[serde(default, deserialize_with = "deserialize_nullable_u16_vec")]
  pub key_share_groups: Option<Option<Vec<u16>>>,
  #[serde(default, deserialize_with = "deserialize_nullable_u16_vec")]
  pub psk_modes: Option<Option<Vec<u16>>>,
  #[serde(default, deserialize_with = "deserialize_nullable_u16_vec")]
  pub extensions: Option<Option<Vec<u16>>>,
  pub status: Option<i8>,
  pub sort: Option<i32>,
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TestTlsProfileBody {
  pub host: Option<String>,
  pub port: Option<u16>,
  pub profile_id: Option<i32>,
}

// ========== Transport Config ==========

#[derive(Debug, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TransportConfig {
  #[serde(skip_serializing_if = "Option::is_none")]
  pub tcp_no_delay: Option<bool>,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub tcp_keep_alive: Option<bool>,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub tcp_keep_alive_initial_delay: Option<i32>,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub connections: Option<i32>,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub pipelining: Option<i32>,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub allow_h2: Option<bool>,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub keep_alive_timeout: Option<i32>,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub keep_alive_max_timeout: Option<i32>,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub headers_timeout: Option<i32>,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub body_timeout: Option<i32>,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub socks_timeout: Option<i32>,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub max_cached_sessions: Option<i32>,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub tls_fingerprint_profile_id: Option<i32>,
}

impl Default for TransportConfig {
  fn default() -> Self {
    Self {
      tcp_no_delay: None,
      tcp_keep_alive: None,
      tcp_keep_alive_initial_delay: None,
      connections: None,
      pipelining: None,
      allow_h2: None,
      keep_alive_timeout: None,
      keep_alive_max_timeout: None,
      headers_timeout: None,
      body_timeout: None,
      socks_timeout: None,
      max_cached_sessions: None,
      tls_fingerprint_profile_id: None,
    }
  }
}

#[derive(Debug, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct UpdateTransportConfigBody {
  #[serde(default, deserialize_with = "deserialize_nullable_bool")]
  pub tcp_no_delay: Option<Option<bool>>,
  #[serde(default, deserialize_with = "deserialize_nullable_bool")]
  pub tcp_keep_alive: Option<Option<bool>>,
  #[serde(default, deserialize_with = "deserialize_nullable_i32")]
  pub tcp_keep_alive_initial_delay: Option<Option<i32>>,
  #[serde(default, deserialize_with = "deserialize_nullable_i32")]
  pub connections: Option<Option<i32>>,
  #[serde(default, deserialize_with = "deserialize_nullable_i32")]
  pub pipelining: Option<Option<i32>>,
  #[serde(default, deserialize_with = "deserialize_nullable_bool")]
  pub allow_h2: Option<Option<bool>>,
  #[serde(default, deserialize_with = "deserialize_nullable_i32")]
  pub keep_alive_timeout: Option<Option<i32>>,
  #[serde(default, deserialize_with = "deserialize_nullable_i32")]
  pub keep_alive_max_timeout: Option<Option<i32>>,
  #[serde(default, deserialize_with = "deserialize_nullable_i32")]
  pub headers_timeout: Option<Option<i32>>,
  #[serde(default, deserialize_with = "deserialize_nullable_i32")]
  pub body_timeout: Option<Option<i32>>,
  #[serde(default, deserialize_with = "deserialize_nullable_i32")]
  pub socks_timeout: Option<Option<i32>>,
  #[serde(default, deserialize_with = "deserialize_nullable_i32")]
  pub max_cached_sessions: Option<Option<i32>>,
  #[serde(default, deserialize_with = "deserialize_nullable_i32")]
  pub tls_fingerprint_profile_id: Option<Option<i32>>,
}

fn deserialize_nullable_json<'de, D>(deserializer: D) -> Result<Option<Option<serde_json::Value>>, D::Error>
where
  D: serde::Deserializer<'de>,
{
  Option::<serde_json::Value>::deserialize(deserializer).map(Some)
}

fn deserialize_nullable_u16_vec<'de, D>(deserializer: D) -> Result<Option<Option<Vec<u16>>>, D::Error>
where
  D: serde::Deserializer<'de>,
{
  Option::<Vec<u16>>::deserialize(deserializer).map(Some)
}

fn deserialize_nullable_bool<'de, D>(deserializer: D) -> Result<Option<Option<bool>>, D::Error>
where
  D: serde::Deserializer<'de>,
{
  Option::<bool>::deserialize(deserializer).map(Some)
}
