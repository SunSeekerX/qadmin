use std::sync::OnceLock;

static WORKER_ID: OnceLock<String> = OnceLock::new();
static WORKER_HOSTNAME: OnceLock<String> = OnceLock::new();

pub fn worker_hostname() -> &'static str {
  WORKER_HOSTNAME.get_or_init(|| {
    std::env::var("HOSTNAME")
      .or_else(|_| std::env::var("COMPUTERNAME"))
      .unwrap_or_else(|_| "unknown".into())
  })
}

// 进程级唯一 worker ID，格式: rust_{hostname}_{pid}
// rust_ 前缀区分语言，hostname 防跨主机碰撞，pid 防同机碰撞
pub fn worker_id() -> &'static str {
  WORKER_ID.get_or_init(|| format!("rust_{}_{}", worker_hostname(), std::process::id()))
}
