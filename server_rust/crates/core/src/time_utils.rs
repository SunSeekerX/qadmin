use chrono::{NaiveDateTime, TimeZone, Utc};

// [人工决策-2026-06-28 18:49:05] 时区显示/解析由固定 +8 偏移改为按 biz_tz()（BIZ_TIMEZONE）解释，DST 安全，
// 对齐 NestJS 时区收敛与「业务日界各端逐字同步」契约（用户确认 qadmin 全量对齐 llysc 时区方案）。
// 函数名 biz 中性；按 biz_tz()（BIZ_TIMEZONE）解释，zone-aware

// 获取当前 UTC 时间
pub fn now_utc() -> NaiveDateTime {
  Utc::now().naive_utc()
}

// UTC NaiveDateTime → 业务时区字符串
pub fn format_biz_time(dt: &NaiveDateTime) -> String {
  biz_tz().from_utc_datetime(dt).format("%Y-%m-%d %H:%M:%S").to_string()
}

// 获取当前业务时区日期 YYYY-MM-DD
pub fn biz_date() -> String {
  Utc::now().with_timezone(&biz_tz()).format("%Y-%m-%d").to_string()
}

// 距离业务时区次日 0 点的秒数
pub fn seconds_to_biz_midnight() -> u64 {
  let tz = biz_tz();
  let now = Utc::now().with_timezone(&tz);
  let tomorrow = (now.date_naive() + chrono::Duration::days(1))
    .and_hms_opt(0, 0, 0)
    .expect("invalid time");
  let tomorrow_utc = tz
    .from_local_datetime(&tomorrow)
    .single()
    .expect("ambiguous time")
    .with_timezone(&Utc);
  (tomorrow_utc - Utc::now()).num_seconds().max(0) as u64
}

// 当前业务时区日期的 00:00:00 对应的 UTC NaiveDateTime (即当天业务零点的 UTC 时刻)
pub fn biz_day_start_utc() -> NaiveDateTime {
  let tz = biz_tz();
  let now = Utc::now().with_timezone(&tz);
  let day_start = now.date_naive().and_hms_opt(0, 0, 0).expect("invalid time");
  tz.from_local_datetime(&day_start)
    .single()
    .expect("ambiguous time")
    .with_timezone(&Utc)
    .naive_utc()
}

// 业务时区字符串 → UTC NaiveDateTime
pub fn parse_biz_time(s: &str) -> Option<NaiveDateTime> {
  let naive = NaiveDateTime::parse_from_str(s, "%Y-%m-%d %H:%M:%S").ok()?;
  Some(biz_tz().from_local_datetime(&naive).single()?.with_timezone(&Utc).naive_utc())
}

// 业务时区时间串 → UTC 起点(纯日期→当天 00:00、datetime→原样)；解析失败 None（站点不写该条件）。对齐 NestJS bizDateRangeWhere
pub fn biz_begin_to_utc(s: &str) -> Option<NaiveDateTime> {
  biz_str_to_utc(s)
}

// 业务时区时间串 → UTC 开区间上界：纯日期(len<=10)→次业务日 00:00、datetime→+1秒，配站点 `lt(上界)` 得右闭；DST 安全(次日按 biz_tz 算)。解析失败 None
pub fn biz_end_exclusive_to_utc(s: &str) -> Option<NaiveDateTime> {
  let s = s.trim();
  if s.len() <= 10 {
    let date = chrono::NaiveDate::parse_from_str(s, "%Y-%m-%d").ok()?;
    let next = date.succ_opt()?.and_hms_opt(0, 0, 0)?;
    Some(biz_tz().from_local_datetime(&next).single()?.with_timezone(&Utc).naive_utc())
  } else {
    Some(biz_str_to_utc(s)? + chrono::Duration::seconds(1))
  }
}

// 业务时区时间串(YYYY-MM-DD HH:MM:SS，兼容纯日期 YYYY-MM-DD) → UTC NaiveDateTime
fn biz_str_to_utc(s: &str) -> Option<NaiveDateTime> {
  let s = s.trim();
  let naive = match NaiveDateTime::parse_from_str(s, "%Y-%m-%d %H:%M:%S") {
    Ok(dt) => dt,
    Err(_) => chrono::NaiveDate::parse_from_str(s, "%Y-%m-%d").ok()?.and_hms_opt(0, 0, 0)?,
  };
  let utc = biz_tz().from_local_datetime(&naive).single()?.with_timezone(&Utc).naive_utc();
  Some(utc)
}

static BIZ_TZ: std::sync::OnceLock<chrono_tz::Tz> = std::sync::OnceLock::new();

// 启动时由 AppConfig.app.biz_timezone 初始化，统一配置单一入口
pub fn init_biz_timezone(tz: &str) {
  let parsed = tz.parse::<chrono_tz::Tz>().unwrap_or(chrono_tz::Asia::Shanghai);
  let _ = BIZ_TZ.set(parsed);
}

// 业务时区（BIZ_TIMEZONE，默认 Asia/Shanghai）；cron 触发时刻、定时清理等按此时区匹配，对齐 NestJS @Cron timeZone / Go cron_fixed
pub fn biz_tz() -> chrono_tz::Tz {
  BIZ_TZ.get().copied().unwrap_or(chrono_tz::Asia::Shanghai)
}
