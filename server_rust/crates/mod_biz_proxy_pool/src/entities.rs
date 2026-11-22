// 代理池模块实体定义
// 对标 NestJS: server/src/modules_biz/proxy_pool/proxy.entities.ts

use sea_orm::entity::prelude::*;
use serde::{Deserialize, Serialize};

// ========== biz_proxy ==========
pub mod biz_proxy {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[serde(rename_all = "camelCase")]
  #[sea_orm(table_name = "biz_proxy")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i32,
    pub tenant_id: i32,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub name: String,
    #[sea_orm(column_type = "String(StringLen::N(500))")]
    pub url: String,
    pub status: i8,     // 1=ENABLED, 2=DISABLED, 3=FAULT
    pub is_healthy: i8, // 1=healthy, 0=unhealthy
    pub last_health_check: Option<DateTime>,
    pub health_check_failures: i32,
    pub total_requests: i64,
    pub success_requests: i64,
    pub avg_latency_ms: i32,
    // 调度相关字段
    pub base_weight: i32,   // 基础权重 (0-100), Tier1=100 Tier2=60 Tier3=30
    pub tier: i8,           // 代理等级 (1=金牌 2=银牌 3=铜牌)
    pub soft_concurrency_limit: i32, // 软并发上限（延迟拐点）
    pub hard_concurrency_limit: i32, // 硬并发上限（失败拐点）
    pub last_capacity_probe: Option<DateTime>, // 上次容量探测时间
    pub transport_config: Option<serde_json::Value>,
    // 代理到期回退（[人工决策-2026-06-14] 对齐 NestJS proxy.entities.ts，列名/类型/默认值精确映射，生产 DB 已有=纯映射无 DDL）
    pub expires_at: Option<DateTime>, // 代理到期时间(空=永不过期)
    #[sea_orm(column_type = "String(StringLen::N(20))")]
    pub fallback_mode: String, // 到期回退模式: none(不动)/direct(直连)/proxy(切备用)
    pub backup_proxy_id: Option<i32>, // 备用代理 ID(fallback_mode=proxy 时用)
    pub expiry_warn_days: i32, // 到期前预警天数(0=不预警)
    // BaseFields
    pub create_time: DateTime,
    pub update_time: DateTime,
    #[sea_orm(column_type = "String(StringLen::N(30))", nullable)]
    pub create_by: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(30))", nullable)]
    pub update_by: Option<String>,
    #[sea_orm(column_type = "Text", nullable)]
    pub remark: Option<String>,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}

// ========== biz_proxy_group ==========
pub mod biz_proxy_group {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[serde(rename_all = "camelCase")]
  #[sea_orm(table_name = "biz_proxy_group")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i32,
    pub tenant_id: i32,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub name: String,
    #[sea_orm(column_type = "String(StringLen::N(500))", nullable)]
    pub description: Option<String>,
    pub status: i8, // 1=enabled, 0=disabled
    pub sort: i32,
    pub transport_config: Option<serde_json::Value>,
    // BaseFields
    pub create_time: DateTime,
    pub update_time: DateTime,
    #[sea_orm(column_type = "String(StringLen::N(30))", nullable)]
    pub create_by: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(30))", nullable)]
    pub update_by: Option<String>,
    #[sea_orm(column_type = "Text", nullable)]
    pub remark: Option<String>,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}

// ========== biz_proxy_group_rel ==========
pub mod biz_proxy_group_rel {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[serde(rename_all = "camelCase")]
  #[sea_orm(table_name = "biz_proxy_group_rel")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i32,
    pub tenant_id: i32,
    pub proxy_id: i32,
    pub group_id: i32,
    // BaseFields
    pub create_time: DateTime,
    pub update_time: DateTime,
    #[sea_orm(column_type = "String(StringLen::N(30))", nullable)]
    pub create_by: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(30))", nullable)]
    pub update_by: Option<String>,
    #[sea_orm(column_type = "Text", nullable)]
    pub remark: Option<String>,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}

// ========== biz_proxy_context_stats ==========
// per-context 聚合快照（定时从 L1 滑动窗口聚合写入，用于冷启动恢复和管理后台趋势看板）
pub mod biz_proxy_context_stats {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[serde(rename_all = "camelCase")]
  #[sea_orm(table_name = "biz_proxy_context_stats")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i32,
    pub proxy_id: i32,
    #[sea_orm(column_type = "String(StringLen::N(50))")]
    pub context_key: String, // 上下文标识（如 openai、anthropic）
    pub avg_latency_ms: i32,
    #[sea_orm(column_type = "Double")]
    pub success_rate: f64, // 0.0000-1.0000（MySQL decimal(5,4) 读写兼容）
    pub request_count: i32,
    pub circuit_open_count: i32,
    pub snapshot_time: DateTime,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}
pub mod biz_proxy_config {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[serde(rename_all = "camelCase")]
  #[sea_orm(table_name = "biz_proxy_config")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i32,
    pub tenant_id: i32,
    #[sea_orm(column_type = "String(StringLen::N(50))", unique)]
    pub config_key: String,
    #[sea_orm(column_type = "String(StringLen::N(255))", nullable)]
    pub config_value: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(255))", nullable)]
    pub description: Option<String>,
    pub config_json: Option<serde_json::Value>,
    // BaseFields
    pub create_time: DateTime,
    pub update_time: DateTime,
    #[sea_orm(column_type = "String(StringLen::N(30))", nullable)]
    pub create_by: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(30))", nullable)]
    pub update_by: Option<String>,
    #[sea_orm(column_type = "Text", nullable)]
    pub remark: Option<String>,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}

// ========== biz_tls_fingerprint_profile ==========
pub mod biz_tls_fingerprint_profile {
  use super::*;

  #[derive(Clone, Debug, PartialEq, DeriveEntityModel, Serialize, Deserialize)]
  #[serde(rename_all = "camelCase")]
  #[sea_orm(table_name = "biz_tls_fingerprint_profile")]
  pub struct Model {
    #[sea_orm(primary_key)]
    pub id: i32,
    pub tenant_id: i32,
    #[sea_orm(column_type = "String(StringLen::N(100))")]
    pub name: String,
    #[sea_orm(column_type = "String(StringLen::N(500))", nullable)]
    pub description: Option<String>,
    #[sea_orm(column_type = "Text", nullable)]
    pub ciphers: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(500))", nullable)]
    pub ecdh_curve: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(500))", nullable)]
    pub sigalgs: Option<String>,
    pub alpn_protocols: Option<serde_json::Value>,
    #[sea_orm(column_type = "String(StringLen::N(20))", nullable)]
    pub min_version: Option<String>,
    #[sea_orm(column_type = "String(StringLen::N(20))", nullable)]
    pub max_version: Option<String>,
    pub enable_grease: i8,
    pub cipher_suites_raw: Option<serde_json::Value>,
    pub curves_raw: Option<serde_json::Value>,
    pub point_formats: Option<serde_json::Value>,
    pub signature_algs_raw: Option<serde_json::Value>,
    pub supported_versions: Option<serde_json::Value>,
    pub key_share_groups: Option<serde_json::Value>,
    pub psk_modes: Option<serde_json::Value>,
    pub extensions: Option<serde_json::Value>,
    pub is_builtin: i8,
    pub status: i8,
    pub sort: i32,
    pub create_time: DateTime,
    pub update_time: DateTime,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub create_by: String,
    #[sea_orm(column_type = "String(StringLen::N(30))")]
    pub update_by: String,
    #[sea_orm(column_type = "String(StringLen::N(255))")]
    pub remark: String,
  }

  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}

  impl ActiveModelBehavior for ActiveModel {}
}
