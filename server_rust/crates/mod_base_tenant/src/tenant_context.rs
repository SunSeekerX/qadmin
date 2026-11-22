use std::cell::Cell;
use std::sync::LazyLock;

// 租户上下文，对齐 NestJS tenant_context。
// Rust 用 tokio::task_local! 贯穿请求链路（中间件 scope 包裹下游），等价 AsyncLocalStorage。
// store 内含可变的 tenant_id 与 ignore，Guard 可在请求中途回填。

pub const SYSTEM_TENANT_ID: i32 = 0;

// 多租户总开关，默认开启（对齐 NestJS TENANT_ENABLE !== 'false'）
static TENANT_ENABLE: LazyLock<bool> =
  LazyLock::new(|| std::env::var("TENANT_ENABLE").map(|v| v != "false").unwrap_or(true));

pub fn is_enabled() -> bool {
  *TENANT_ENABLE
}

// 可变请求态：tenant_id（None=未知，待 Guard 回填）+ ignore
pub struct TenantStore {
  pub tenant_id: Cell<Option<i32>>,
  pub ignore: Cell<bool>,
}

tokio::task_local! {
  static TENANT_STORE: TenantStore;
}

// 建立租户上下文并执行下游（中间件用）
pub async fn run_with_store<F, T>(tenant_id: Option<i32>, ignore: bool, fut: F) -> T
where
  F: std::future::Future<Output = T>,
{
  let store = TenantStore {
    tenant_id: Cell::new(tenant_id),
    ignore: Cell::new(ignore),
  };
  TENANT_STORE.scope(store, fut).await
}

// 在指定租户上下文下执行（cron tenantScope=1 按租户遍历用），对齐 NestJS runWithTenant
pub async fn run_with_tenant<F, T>(tenant_id: i32, fut: F) -> T
where
  F: std::future::Future<Output = T>,
{
  run_with_store(Some(tenant_id), false, fut).await
}

// 忽略租户过滤执行（系统级任务/cron），对齐 NestJS runIgnore
pub async fn run_ignore<F, T>(fut: F) -> T
where
  F: std::future::Future<Output = T>,
{
  run_with_store(None, true, fut).await
}

pub fn get_tenant_id() -> Option<i32> {
  TENANT_STORE.try_with(|s| s.tenant_id.get()).unwrap_or(None)
}

// Guard 回填租户号（mutate 当前 store，整条链路可见）
pub fn set_tenant_id(tenant_id: i32) {
  let _ = TENANT_STORE.try_with(|s| s.tenant_id.set(Some(tenant_id)));
}

pub fn is_ignore() -> bool {
  TENANT_STORE.try_with(|s| s.ignore.get()).unwrap_or(false)
}

pub fn set_ignore(ignore: bool) {
  let _ = TENANT_STORE.try_with(|s| s.ignore.set(ignore));
}

// 当前查询应过滤的 tenant_id（None=不过滤：未启用/ignore/上下文无租户号），对齐 NestJS applyTenant/tenantWhere
pub fn tenant_filter_id() -> Option<i32> {
  if !is_enabled() || is_ignore() {
    return None;
  }
  get_tenant_id()
}

// 插入时应写入的 tenant_id（对齐 NestJS subscriber beforeInsert 的 getRequiredTenantId）：
// 上下文租户号，未启用或缺省回退系统租户 0
pub fn tenant_for_insert() -> i32 {
  if !is_enabled() {
    return SYSTEM_TENANT_ID;
  }
  get_tenant_id().unwrap_or(SYSTEM_TENANT_ID)
}
