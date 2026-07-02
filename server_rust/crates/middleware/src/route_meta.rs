// 重导出 core 的路由元数据类型，方便 mod_system/mod_monitor 使用
pub use qadmin_core::auth::{
  BusinessType, DataScopeOpt, LogOption, Logical, PermRequirement, RepeatSubmitOpt,
  RoleRequirement, RouteMetadata, log_op, perm, perms, public, roles,
};
