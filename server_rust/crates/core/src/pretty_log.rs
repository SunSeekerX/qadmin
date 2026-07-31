use std::fmt;
use std::sync::OnceLock;

use tracing::{Event, Level, Subscriber};
use tracing::field::{Field, Visit};
use tracing_subscriber::fmt::format::{self, FormatEvent, FormatFields};
use tracing_subscriber::fmt::FmtContext;
use tracing_subscriber::registry::LookupSpan;

use crate::colors;

static BIZ_TZ: OnceLock<chrono_tz::Tz> = OnceLock::new();

pub fn init_biz_timezone(tz: &str) {
  let parsed = tz.parse::<chrono_tz::Tz>().unwrap_or_else(|_| {
    eprintln!("[pretty_log] 无法解析时区 {tz}，回退 Asia/Shanghai");
    chrono_tz::Asia::Shanghai
  });
  let _ = BIZ_TZ.set(parsed);
}

fn biz_tz() -> chrono_tz::Tz {
  *BIZ_TZ.get_or_init(|| chrono_tz::Asia::Shanghai)
}

pub struct NestFormatter {
  pid: u32,
}

impl NestFormatter {
  pub fn new() -> Self {
    Self { pid: std::process::id() }
  }
}

impl<S, N> FormatEvent<S, N> for NestFormatter
where
  S: Subscriber + for<'a> LookupSpan<'a>,
  N: for<'a> FormatFields<'a> + 'static,
{
  fn format_event(
    &self,
    _ctx: &FmtContext<'_, S, N>,
    mut writer: format::Writer<'_>,
    event: &Event<'_>,
  ) -> fmt::Result {
    let meta = event.metadata();
    let level = meta.level();

    // [Rust] PID  - YYYY-MM-DD HH:mm:ss  LEVEL [target] message（与 NestJS/Go 日志时间格式对齐）
    // 颜色跟随 colors::init 全局开关：prod 关颜色后本 formatter 输出纯文本，可直接落盘
    let color_on = colors::is_color_enabled();
    let bj_now = chrono::Utc::now().with_timezone(&biz_tz());
    write!(
      writer,
      "{yellow}[Rust]{reset} {pid}  - {time}  {level_colored} {yellow}[{target}]{reset} ",
      yellow = if color_on { colors::YELLOW } else { "" },
      reset = if color_on { colors::RESET } else { "" },
      pid = self.pid,
      time = bj_now.format("%Y-%m-%d %H:%M:%S"),
      level_colored = color_level(level),
      target = short_target(meta.target()),
    )?;

    // 直接用 Display 输出 message 字段，避免 Debug 转义 ANSI 码
    let mut visitor = MessageVisitor { writer: &mut writer, has_message: false };
    event.record(&mut visitor);

    writeln!(writer)
  }
}

struct MessageVisitor<'a, 'b> {
  writer: &'a mut format::Writer<'b>,
  has_message: bool,
}

impl<'a, 'b> Visit for MessageVisitor<'a, 'b> {
  fn record_debug(&mut self, field: &Field, value: &dyn fmt::Debug) {
    // tracing 的 message 字段值类型是 fmt::Arguments（由 info!/warn!/error! 宏的
    // format_args! 生成）。fmt::Arguments 的 Debug::fmt 实现直接委托给 Display::fmt
    // （见 std::fmt::Arguments 源码），不加引号、不转义。所以对 message 字段
    // write!("{:?}", value) 等价于原样输出，ANSI 转义序列不会被破坏。
    // &str 类型会走 record_str 而非 record_debug，不在此分支处理。
    if field.name() == "message" {
      if !self.has_message {
        let _ = write!(self.writer, "{:?}", value);
        self.has_message = true;
      }
    } else {
      let sep = if self.has_message { " " } else { "" };
      let _ = write!(self.writer, "{}{}={:?}", sep, field.name(), value);
    }
  }

  fn record_str(&mut self, field: &Field, value: &str) {
    if field.name() == "message" {
      if !self.has_message {
        let _ = write!(self.writer, "{}", value);
        self.has_message = true;
      }
    } else {
      let sep = if self.has_message { " " } else { "" };
      let _ = write!(self.writer, "{}{}={}", sep, field.name(), value);
    }
  }
}

fn level_str(level: &Level) -> &'static str {
  match *level {
    Level::TRACE => "TRACE",
    Level::DEBUG => "DEBUG",
    Level::INFO => "  LOG",
    Level::WARN => " WARN",
    Level::ERROR => "ERROR",
  }
}

fn color_level(level: &Level) -> String {
  if !colors::is_color_enabled() {
    return level_str(level).to_string();
  }
  let color = match *level {
    Level::TRACE => colors::GRAY,
    Level::DEBUG => colors::CYAN,
    Level::INFO => colors::GREEN,
    Level::WARN => colors::YELLOW,
    Level::ERROR => colors::RED,
  };
  format!("{}{}{}", color, level_str(level), colors::RESET)
}

fn short_target(target: &str) -> &str {
  // qadmin_mod_system::sys_user_handler -> sys_user_handler
  // qadmin_middleware::request_log -> request_log
  target.rsplit("::").next().unwrap_or(target)
}
