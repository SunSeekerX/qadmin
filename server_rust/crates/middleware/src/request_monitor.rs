use std::collections::HashMap;
use std::sync::mpsc::{SyncSender, TrySendError, sync_channel};
use std::sync::{Arc, Mutex, OnceLock};

use serde::Serialize;

#[derive(Clone, Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ApiRequestRecord {
  pub timestamp: i64,
  pub method: String,
  pub path: String,
  pub status_code: u16,
  pub duration: u64,
  pub ip: String,
}

#[derive(Default)]
struct RingBuffer<T> {
  capacity: usize,
  buffer: Vec<T>,
  pointer: usize,
}

impl<T: Clone> RingBuffer<T> {
  fn new(capacity: usize) -> Self {
    Self {
      capacity,
      buffer: Vec::new(),
      pointer: 0,
    }
  }

  fn push(&mut self, item: T) {
    if self.buffer.len() < self.capacity {
      self.buffer.push(item);
    } else {
      self.buffer[self.pointer] = item;
    }
    self.pointer = (self.pointer + 1) % self.capacity;
  }

  fn get_all(&self) -> Vec<T> {
    if self.buffer.len() < self.capacity {
      return self.buffer.iter().rev().cloned().collect();
    }
    self.buffer[self.pointer..]
      .iter()
      .chain(self.buffer[..self.pointer].iter())
      .rev()
      .cloned()
      .collect()
  }
}

#[derive(Clone, Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ApiPathStatsRow {
  pub method: String,
  pub path: String,
  pub count: u64,
  pub error_rate: f64,
  pub p50: u64,
  pub p95: u64,
  pub p99: u64,
  pub max: u64,
}

#[derive(Clone, Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ApiStatsSnapshot {
  pub paths: Vec<ApiPathStatsRow>,
  pub total_requests: u64,
  pub total_errors: u64,
}

struct ApiPathStats {
  count: u64,
  error_count: u64,
  durations: Vec<u64>,
  max_duration: u64,
}

impl ApiPathStats {
  fn new() -> Self {
    Self {
      count: 0,
      error_count: 0,
      durations: Vec::new(),
      max_duration: 0,
    }
  }
}

pub struct RequestMonitorService {
  slow_requests: RingBuffer<ApiRequestRecord>,
  recent_errors: RingBuffer<ApiRequestRecord>,
  hourly_stats: HashMap<String, ApiPathStats>,
  last_cleanup_at_ms: i64,
}

impl RequestMonitorService {
  fn new() -> Self {
    Self {
      slow_requests: RingBuffer::new(500),
      recent_errors: RingBuffer::new(200),
      hourly_stats: HashMap::new(),
      last_cleanup_at_ms: 0,
    }
  }

  fn hour_key(timestamp_ms: i64) -> String {
    chrono::DateTime::from_timestamp_millis(timestamp_ms)
      .map(|value| value.naive_utc().format("%Y-%m-%d %H").to_string())
      .unwrap_or_else(|| chrono::Utc::now().format("%Y-%m-%d %H").to_string())
  }

  fn normalize_path(path: &str) -> String {
    path
      .split('/')
      .map(|segment| {
        if segment.is_empty() {
          return String::new();
        }
        if segment.parse::<i64>().is_ok() {
          return ":id".to_string();
        }
        if segment.len() >= 24 && segment.chars().all(|ch| ch.is_ascii_hexdigit() || ch == '-') {
          return ":id".to_string();
        }
        segment.to_string()
      })
      .collect::<Vec<_>>()
      .join("/")
  }

  fn is_hour_expired(hour_key: &str, max_hours: i64) -> bool {
    let Ok(hour) = chrono::NaiveDateTime::parse_from_str(&format!("{hour_key}:00:00"), "%Y-%m-%d %H:%M:%S") else {
      return true;
    };
    let cutoff = chrono::Utc::now().naive_utc() - chrono::Duration::hours(max_hours);
    hour < cutoff
  }

  fn cleanup_expired_hours(&mut self) {
    self.hourly_stats.retain(|key, _| {
      key.rsplit_once(':')
        .map(|(_, hour_key)| !Self::is_hour_expired(hour_key, 24))
        .unwrap_or(false)
    });
  }

  fn percentile(sorted: &[u64], pct: f64) -> u64 {
    if sorted.is_empty() {
      return 0;
    }
    let index = ((sorted.len() as f64) * pct).floor() as usize;
    sorted[index.min(sorted.len() - 1)]
  }

  pub fn record(&mut self, mut record: ApiRequestRecord) {
    record.path = Self::normalize_path(&record.path);
    let hour_key = Self::hour_key(record.timestamp);
    if self.last_cleanup_at_ms == 0 || record.timestamp - self.last_cleanup_at_ms >= 60_000 {
      self.cleanup_expired_hours();
      self.last_cleanup_at_ms = record.timestamp;
    }

    let key = format!("{}:{}:{}", record.method, record.path, hour_key);
    let stats = self.hourly_stats.entry(key).or_insert_with(ApiPathStats::new);
    stats.count += 1;
    if record.status_code >= 400 {
      stats.error_count += 1;
    }
    stats.max_duration = stats.max_duration.max(record.duration);
    stats.durations.push(record.duration);
    if stats.durations.len() > 500 {
      let drop_count = stats.durations.len() - 500;
      stats.durations.drain(0..drop_count);
    }

    if record.duration >= 2000 {
      self.slow_requests.push(record.clone());
    }
    if record.status_code >= 400 {
      self.recent_errors.push(record);
    }
  }

  pub fn get_slow_requests(&self, limit: usize, hours: i64) -> Vec<ApiRequestRecord> {
    let cutoff = chrono::Utc::now().timestamp_millis() - chrono::Duration::hours(hours).num_milliseconds();
    self.slow_requests.get_all().into_iter()
      .filter(|row| row.timestamp >= cutoff)
      .take(limit)
      .collect()
  }

  pub fn get_recent_errors(&self, limit: usize, hours: i64) -> Vec<ApiRequestRecord> {
    let cutoff = chrono::Utc::now().timestamp_millis() - chrono::Duration::hours(hours).num_milliseconds();
    self.recent_errors.get_all().into_iter()
      .filter(|row| row.timestamp >= cutoff)
      .take(limit)
      .collect()
  }

  pub fn get_api_stats(&self, hours: i64, sort: &str) -> ApiStatsSnapshot {
    let mut total_requests = 0u64;
    let mut total_errors = 0u64;
    let mut merged = HashMap::<String, (String, String, u64, u64, Vec<u64>, u64)>::new();

    for (key, stats) in &self.hourly_stats {
      let Some((method_path, hour_key)) = key.rsplit_once(':') else {
        continue;
      };
      if Self::is_hour_expired(hour_key, hours) {
        continue;
      }
      let Some((method, path)) = method_path.split_once(':') else {
        continue;
      };
      total_requests += stats.count;
      total_errors += stats.error_count;
      let entry = merged.entry(method_path.to_string())
        .or_insert_with(|| (method.to_string(), path.to_string(), 0, 0, Vec::new(), 0));
      entry.2 += stats.count;
      entry.3 += stats.error_count;
      entry.4.extend_from_slice(&stats.durations);
      entry.5 = entry.5.max(stats.max_duration);
    }

    let mut paths = Vec::<ApiPathStatsRow>::new();
    for (_, (method, path, count, error_count, mut durations, max_duration)) in merged {
      durations.sort_unstable();
      paths.push(ApiPathStatsRow {
        method,
        path,
        count,
        error_rate: if count > 0 { ((error_count as f64 / count as f64) * 1000.0).round() / 10.0 } else { 0.0 },
        p50: Self::percentile(&durations, 0.5),
        p95: Self::percentile(&durations, 0.95),
        p99: Self::percentile(&durations, 0.99),
        max: max_duration,
      });
    }

    match sort {
      "count" => paths.sort_by(|left, right| right.count.cmp(&left.count)),
      "errorRate" => paths.sort_by(|left, right| right.error_rate.partial_cmp(&left.error_rate).unwrap_or(std::cmp::Ordering::Equal)),
      _ => paths.sort_by(|left, right| right.p99.cmp(&left.p99)),
    }

    ApiStatsSnapshot {
      paths,
      total_requests,
      total_errors,
    }
  }
}

static REQUEST_MONITOR: OnceLock<(Arc<Mutex<RequestMonitorService>>, SyncSender<ApiRequestRecord>)> = OnceLock::new();

fn global_monitor_runtime() -> &'static (Arc<Mutex<RequestMonitorService>>, SyncSender<ApiRequestRecord>) {
  REQUEST_MONITOR.get_or_init(|| {
    let monitor = Arc::new(Mutex::new(RequestMonitorService::new()));
    let (tx, rx) = sync_channel::<ApiRequestRecord>(4096);
    let monitor_for_thread = Arc::clone(&monitor);
    let _ = std::thread::Builder::new()
      .name("request-monitor".to_string())
      .spawn(move || {
        while let Ok(record) = rx.recv() {
          if let Ok(mut monitor) = monitor_for_thread.lock() {
            monitor.record(record);
          }
        }
      });
    (monitor, tx)
  })
}

fn global_monitor() -> &'static Arc<Mutex<RequestMonitorService>> {
  &global_monitor_runtime().0
}

fn global_monitor_tx() -> &'static SyncSender<ApiRequestRecord> {
  &global_monitor_runtime().1
}

pub fn record_api_request(record: ApiRequestRecord) {
  match global_monitor_tx().try_send(record) {
    Ok(()) | Err(TrySendError::Full(_)) => {}
    Err(TrySendError::Disconnected(_)) => {}
  }
}

pub fn get_api_slow_requests(limit: usize) -> Vec<ApiRequestRecord> {
  global_monitor().lock().map(|monitor| monitor.get_slow_requests(limit, 24)).unwrap_or_default()
}

pub fn get_api_recent_errors(limit: usize) -> Vec<ApiRequestRecord> {
  global_monitor().lock().map(|monitor| monitor.get_recent_errors(limit, 24)).unwrap_or_default()
}

pub fn get_api_stats(hours: i64, sort: &str) -> ApiStatsSnapshot {
  global_monitor().lock().map(|monitor| monitor.get_api_stats(hours, sort)).unwrap_or(ApiStatsSnapshot {
    paths: Vec::new(),
    total_requests: 0,
    total_errors: 0,
  })
}
