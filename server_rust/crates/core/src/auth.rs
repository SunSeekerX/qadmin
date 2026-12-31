use serde::{Deserialize, Serialize};

// JWT Claims - Admin 管理员
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct AdminClaims {
  #[serde(rename = "userId")]
  pub user_id: i64,
  pub pv: i32, // password version
  pub exp: u64,
  #[serde(default)]
  pub iat: u64,
  #[serde(default)]
  pub sat: u64,
  #[serde(default)]
  pub idle: u64,
  #[serde(default)]
  pub sid: Option<String>,
  // 多租户：所属租户编号（0=系统租户/平台超管）
  #[serde(rename = "tenantId", default)]
  pub tenant_id: i32,
}

// 从 JWT 解析出来注入到请求的当前用户
#[derive(Debug, Clone)]
pub struct CurrentUser {
  pub user_id: i64,
  pub tenant_id: i32,
}

// 逻辑运算（角色/权限校验）
#[derive(Debug, Clone, PartialEq)]
pub enum Logical {
  Or,
  And,
}

// 角色要求
#[derive(Debug, Clone)]
pub struct RoleRequirement {
  pub roles: Vec<String>,
  pub logical: Logical,
}

// 权限要求
#[derive(Debug, Clone)]
pub struct PermRequirement {
  pub permissions: Vec<String>,
  pub logical: Logical,
}

// 防重复提交选项
#[derive(Debug, Clone)]
pub struct RepeatSubmitOpt {
  pub interval: u64, // 秒，默认 5
}

// 操作日志选项
#[derive(Debug, Clone)]
pub struct LogOption {
  pub title: String,
  pub business_type: BusinessType,
  pub is_save_request_data: bool,
  pub is_save_response_data: bool,
}

#[derive(Debug, Clone)]
pub enum BusinessType {
  Other = 1,
  Insert = 2,
  Update = 3,
  Delete = 4,
  Grant = 5,
  Export = 6,
  Import = 7,
  Force = 8,
  Clean = 9,
}

// 数据权限选项
#[derive(Debug, Clone)]
pub struct DataScopeOpt {
  pub dept_alias: String,
  pub user_alias: String,
}

// 路由元数据 - 替代 NestJS 装饰器
#[derive(Debug, Clone, Default)]
pub struct RouteMetadata {
  pub is_public: bool,
  pub keep_raw_response: bool,
  pub required_roles: Option<RoleRequirement>,
  pub required_perms: Option<PermRequirement>,
  pub repeat_submit: Option<RepeatSubmitOpt>,
  pub log_option: Option<LogOption>,
  pub data_scope: Option<DataScopeOpt>,
}

// 辅助构造函数
pub fn public() -> RouteMetadata {
  RouteMetadata {
    is_public: true,
    ..Default::default()
  }
}

pub fn perm(p: &str) -> PermRequirement {
  PermRequirement {
    permissions: vec![p.to_string()],
    logical: Logical::Or,
  }
}

pub fn perms(ps: &[&str], logical: Logical) -> PermRequirement {
  PermRequirement {
    permissions: ps.iter().map(|s| s.to_string()).collect(),
    logical,
  }
}

pub fn roles(rs: &[&str], logical: Logical) -> RoleRequirement {
  RoleRequirement {
    roles: rs.iter().map(|s| s.to_string()).collect(),
    logical,
  }
}

pub fn log_op(title: &str, biz_type: BusinessType) -> LogOption {
  LogOption {
    title: title.to_string(),
    business_type: biz_type,
    is_save_request_data: true,
    is_save_response_data: true,
  }
}

pub fn log_op_no_resp(title: &str, biz_type: BusinessType) -> LogOption {
  LogOption {
    title: title.to_string(),
    business_type: biz_type,
    is_save_request_data: true,
    is_save_response_data: false,
  }
}

pub fn log_op_no_req(title: &str, biz_type: BusinessType) -> LogOption {
  LogOption {
    title: title.to_string(),
    business_type: biz_type,
    is_save_request_data: false,
    is_save_response_data: true,
  }
}

#[derive(Clone)]
pub struct RequestIdentity(pub std::sync::Arc<std::sync::atomic::AtomicI64>);
