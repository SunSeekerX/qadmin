use std::sync::OnceLock;

// ANSI 颜色常量
pub const RESET: &str = "\x1b[0m";
pub const BOLD: &str = "\x1b[1m";
pub const RED: &str = "\x1b[31m";
pub const GREEN: &str = "\x1b[32m";
pub const YELLOW: &str = "\x1b[33m";
pub const CYAN: &str = "\x1b[36m";
pub const MAGENTA: &str = "\x1b[35m";
pub const GRAY: &str = "\x1b[90m";

static IS_DEV: OnceLock<bool> = OnceLock::new();

pub fn init(is_dev: bool) {
  let _ = IS_DEV.set(is_dev);
}

pub fn is_color_enabled() -> bool {
  *IS_DEV.get().unwrap_or(&false)
}

pub fn color_method(method: &str) -> &'static str {
  if !is_color_enabled() { return ""; }
  match method.as_bytes() {
    b"GET" | b"HEAD" => GREEN,
    b"POST" => YELLOW,
    b"PUT" => CYAN,
    b"DELETE" => RED,
    b"PATCH" => MAGENTA,
    _ => "",
  }
}

pub fn color_status(status: u16) -> &'static str {
  if !is_color_enabled() { return ""; }
  match status {
    500.. => RED,
    400..=499 => YELLOW,
    300..=399 => CYAN,
    _ => GREEN,
  }
}

pub fn color_duration(ms: u64) -> &'static str {
  if !is_color_enabled() { return ""; }
  match ms {
    1001.. => RED,
    201..=1000 => YELLOW,
    _ => GREEN,
  }
}

pub fn reset_if_color() -> &'static str {
  if is_color_enabled() { RESET } else { "" }
}
