use serde::Serialize;
use sysinfo::System;
use qadmin_core::error::{AppError, AppResult};

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ServerInfo {
  pub cpu: CpuInfo,
  pub mem: MemInfo,
  pub sys: SysInfo,
  pub node: NodeInfo,
  pub sys_files: Vec<DiskInfo>,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct CpuInfo {
  pub brand: String,
  pub cpu_num: usize,
  pub physical_cores: usize,
  pub total: f32,
  pub sys: f32,
  pub used: f32,
  pub wait: f32,
  pub free: f32,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct MemInfo {
  pub total: f64,
  pub used: f64,
  pub free: f64,
  pub usage: f64,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct SysInfo {
  pub computer_name: String,
  pub computer_ip: String,
  pub os_name: String,
  pub os_arch: String,
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct NodeInfo {
  pub title: String,
  pub version: String,
  pub uptime: String,
  pub exec_path: String,
  pub cwd: String,
  pub load_avg: [f64; 3],
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct DiskInfo {
  pub dir_name: String,
  pub sys_type_name: String,
  pub type_name: String,
  pub total: f64,
  pub free: f64,
  pub used: f64,
  pub usage: f64,
}

// 进程启动时间（用于计算 uptime）
static PROCESS_START: std::sync::OnceLock<std::time::Instant> = std::sync::OnceLock::new();

pub fn init_process_start() {
  PROCESS_START.get_or_init(std::time::Instant::now);
}

fn get_process_uptime_formatted() -> String {
  let elapsed = PROCESS_START
    .get()
    .map(|s| s.elapsed())
    .unwrap_or_default();
  let secs = elapsed.as_secs();
  let days = secs / 86400;
  let hours = (secs % 86400) / 3600;
  let minutes = (secs % 3600) / 60;
  format!("{}天{}小时{}分钟", days, hours, minutes)
}

pub fn get_process_uptime_secs() -> u64 {
  PROCESS_START
    .get()
    .map(|s| s.elapsed().as_secs())
    .unwrap_or(0)
}

fn get_load_avg() -> [f64; 3] {
  std::fs::read_to_string("/proc/loadavg")
    .ok()
    .and_then(|s| {
      let parts: Vec<&str> = s.split_whitespace().collect();
      if parts.len() >= 3 {
        Some([
          parts[0].parse().unwrap_or(0.0),
          parts[1].parse().unwrap_or(0.0),
          parts[2].parse().unwrap_or(0.0),
        ])
      } else {
        None
      }
    })
    .unwrap_or([0.0, 0.0, 0.0])
}

fn detect_local_ip() -> String {
  // 尝试从 /proc/net/route 找默认网关对应的接口 IP
  // 简单方案：遍历网络接口找第一个非回环的 IPv4
  std::fs::read_to_string("/proc/net/fib_trie")
    .ok()
    .and_then(|_| {
      // 备选：用 hostname -I
      std::process::Command::new("hostname")
        .arg("-I")
        .output()
        .ok()
        .and_then(|output| {
          let s = String::from_utf8_lossy(&output.stdout);
          s.split_whitespace()
            .next()
            .map(|ip| ip.to_string())
        })
    })
    .unwrap_or_else(|| "0.0.0.0".to_string())
}

// 构建完整的 ServerInfo（dashboard 和 /monitor/server 共用）
pub fn build_server_info() -> AppResult<ServerInfo> {
  let mut sys = System::new_all().map_err(|e| AppError::Internal(format!("系统信息读取失败: {e}")))?;
  sys.refresh_all();

  // CPU
  let cpu_num = sys.cpus().len();
  let cpu_usage: f32 = sys.global_cpu_usage();
  let brand = sys
    .cpus()
    .first()
    .map(|c| c.brand().to_string())
    .unwrap_or_default();
  let physical_cores = System::physical_core_count().unwrap_or(cpu_num);

  // 内存 (GB)
  let total_mem = sys.total_memory() as f64 / 1073741824.0;
  let used_mem = sys.used_memory() as f64 / 1073741824.0;
  let free_mem = total_mem - used_mem;
  let mem_usage = if total_mem > 0.0 {
    used_mem / total_mem * 100.0
  } else {
    0.0
  };

  // 系统信息
  let os_name = System::name().unwrap_or_else(|_| "Unknown".to_string());
  let os_arch = std::env::consts::ARCH.to_string();
  let hostname = System::host_name().unwrap_or_else(|_| "Unknown".to_string());

  // 磁盘
  let disks = sysinfo::Disks::new_with_refreshed_list().map_err(|e| AppError::Internal(format!("磁盘信息读取失败: {e}")))?;
  let sys_files: Vec<DiskInfo> = disks
    .iter()
    .map(|disk| {
      let total = disk.total_space();
      let available = disk.available_space();
      let used = total.saturating_sub(available);
      let usage = if total > 0 {
        used as f64 / total as f64 * 100.0
      } else {
        0.0
      };
      DiskInfo {
        dir_name: disk.mount_point().to_string_lossy().to_string(),
        sys_type_name: disk.file_system().to_string_lossy().to_string(),
        type_name: format!("{:?}", disk.kind()),
        total: round2(total as f64 / 1073741824.0),
        free: round2(available as f64 / 1073741824.0),
        used: round2(used as f64 / 1073741824.0),
        usage: round2(usage),
      }
    })
    .collect();

  Ok(ServerInfo {
    cpu: CpuInfo {
      brand,
      cpu_num,
      physical_cores,
      total: 100.0,
      sys: 0.0,
      used: cpu_usage,
      wait: 0.0,
      free: 100.0 - cpu_usage,
    },
    mem: MemInfo {
      total: round2(total_mem),
      used: round2(used_mem),
      free: round2(free_mem),
      usage: round2(mem_usage),
    },
    sys: SysInfo {
      computer_name: hostname,
      computer_ip: detect_local_ip(),
      os_name,
      os_arch,
    },
    node: NodeInfo {
      title: "Rust/Tokio".to_string(),
      version: env!("CARGO_PKG_VERSION").to_string(),
      uptime: get_process_uptime_formatted(),
      exec_path: std::env::current_exe()
        .map(|p| p.display().to_string())
        .unwrap_or_default(),
      cwd: std::env::current_dir()
        .map(|p| p.display().to_string())
        .unwrap_or_default(),
      load_avg: get_load_avg(),
    },
    sys_files,
  })
}

fn round2(v: f64) -> f64 {
  (v * 100.0).round() / 100.0
}
