use std::sync::Mutex;

use tracing::{Event, Level, Subscriber};
use tracing_subscriber::layer::{Context, Layer};

// ========== SlowQuery 数据结构 ==========

#[derive(Clone, serde::Serialize)]
pub struct SlowQuery {
  pub sql: String,
  pub duration_ms: u64,
  pub timestamp: i64,
  pub is_error: bool,
  #[serde(skip_serializing_if = "Option::is_none")]
  pub error: Option<String>,
}

// ========== 环形缓冲区 ==========

pub struct SlowQueryCollector {
  buffer: Mutex<Vec<SlowQuery>>,
  pointer: Mutex<usize>,
  capacity: usize,
}

impl SlowQueryCollector {
  pub fn new(capacity: usize) -> Self {
    Self {
      buffer: Mutex::new(Vec::with_capacity(capacity)),
      pointer: Mutex::new(0),
      capacity,
    }
  }

  pub fn add(&self, entry: SlowQuery) {
    let mut buffer = self.buffer.lock().unwrap();
    let mut pointer = self.pointer.lock().unwrap();
    if buffer.len() < self.capacity {
      buffer.push(entry);
    } else {
      buffer[*pointer] = entry;
    }
    *pointer = (*pointer + 1) % self.capacity;
  }

  pub fn get_all(&self) -> Vec<SlowQuery> {
    let buffer = self.buffer.lock().unwrap();
    let pointer = self.pointer.lock().unwrap();
    if buffer.is_empty() {
      return vec![];
    }
    let mut result = if buffer.len() < self.capacity {
      buffer.clone()
    } else {
      let mut v = buffer[*pointer..].to_vec();
      v.extend_from_slice(&buffer[..*pointer]);
      v
    };
    result.reverse();
    result
  }

  pub fn clear(&self) {
    let mut buffer = self.buffer.lock().unwrap();
    let mut pointer = self.pointer.lock().unwrap();
    buffer.clear();
    *pointer = 0;
  }

  pub fn size(&self) -> usize {
    self.buffer.lock().unwrap().len()
  }
}

// 全局单例
static SLOW_QUERIES: std::sync::OnceLock<SlowQueryCollector> = std::sync::OnceLock::new();

pub fn slow_queries() -> &'static SlowQueryCollector {
  SLOW_QUERIES.get_or_init(|| SlowQueryCollector::new(200))
}

// ========== tracing Layer ==========

pub struct SlowQueryLayer;

impl<S: Subscriber> Layer<S> for SlowQueryLayer {
  fn on_event(&self, event: &Event<'_>, _ctx: Context<'_, S>) {
    let meta = event.metadata();
    // sqlx 慢查询会以 WARN 级别从 sqlx::query target 发出
    if meta.level() != &Level::WARN {
      return;
    }
    let target = meta.target();
    if !target.starts_with("sqlx") {
      return;
    }

    // 提取字段
    let mut visitor = SqlxVisitor::default();
    event.record(&mut visitor);

    let duration_ms = (visitor.elapsed_secs * 1000.0) as u64;
    // 优先 db.statement（完整 SQL），fallback 到 summary（摘要）
    let sql = visitor.db_statement.or(visitor.summary).unwrap_or_default();

    slow_queries().add(SlowQuery {
      sql,
      duration_ms,
      timestamp: chrono::Utc::now().timestamp_millis(),
      is_error: false,
      error: None,
    });
  }
}

#[derive(Default)]
struct SqlxVisitor {
  elapsed_secs: f64,
  summary: Option<String>,
  db_statement: Option<String>,
}

impl tracing::field::Visit for SqlxVisitor {
  fn record_f64(&mut self, field: &tracing::field::Field, value: f64) {
    if field.name() == "elapsed_secs" || field.name() == "elapsed" {
      self.elapsed_secs = value;
    }
  }
  fn record_str(&mut self, field: &tracing::field::Field, value: &str) {
    match field.name() {
      "db.statement" => self.db_statement = Some(value.to_string()),
      "summary" | "sql" => self.summary = Some(value.to_string()),
      _ => {}
    }
  }
  fn record_debug(&mut self, field: &tracing::field::Field, value: &dyn std::fmt::Debug) {
    match field.name() {
      "db.statement" => self.db_statement = Some(format!("{:?}", value)),
      "summary" | "sql" => self.summary = Some(format!("{:?}", value)),
      _ => {}
    }
  }
}
