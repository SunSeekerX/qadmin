use chrono::Timelike;
use sea_orm::{ConnectionTrait, DatabaseConnection, Statement};
use tracing::warn;

use qadmin_core::time_utils;

// ========== 数据结构 ==========

pub struct LoginLogParams<'a> {
  pub username: &'a str,
  pub ip: &'a str,
  pub user_agent: &'a str,
  pub status: &'a str, // "0" 成功, "1" 失败
  pub msg: &'a str,
  pub login_attempts: i64,
}

pub struct LoginLogResult {
  pub risk_score: i8,
  pub risk_detail: String,
}

// ========== 纯函数：风险评分计算 ==========

pub struct RiskInput {
  pub is_new_ip: bool,
  pub utc_hour: u32,
  pub login_attempts: i64,
}

pub fn calc_risk_score(input: &RiskInput) -> (i8, String) {
  let mut detail = serde_json::Map::new();

  if input.is_new_ip {
    detail.insert("newIp".to_string(), serde_json::json!(20));
  }

  // 异常时间 (0:00-6:00 UTC+8)
  let bj_hour = (input.utc_hour + 8) % 24;
  if bj_hour < 6 {
    detail.insert("oddHour".to_string(), serde_json::json!(10));
  }

  if input.login_attempts >= 3 {
    detail.insert("consecutiveFails".to_string(), serde_json::json!(25));
  }

  let total: i64 = detail.values().filter_map(|v| v.as_i64()).sum();
  let score = total.min(100) as i8;
  let detail_str = if detail.is_empty() {
    String::new()
  } else {
    serde_json::Value::Object(detail).to_string()
  };
  (score, detail_str)
}

// ========== Service 层 ==========

pub struct LoginLogService;

impl LoginLogService {
  pub async fn record_login_log(
    db: &DatabaseConnection,
    params: &LoginLogParams<'_>,
  ) -> LoginLogResult {
    let (browser, os) = parse_user_agent(params.user_agent);
    let now = time_utils::now_utc();
    let is_success = params.status == "0";

    // 风险评分（仅成功登录）
    let mut risk_score: i8 = 0;
    let mut risk_detail = String::new();
    if is_success {
      let is_new_ip = match query_known_ip(db, params.username, params.ip).await {
        Ok(known) => !known,
        Err(e) => {
          warn!("查询风险因子失败: {e}");
          false
        }
      };
      let (score, detail) = calc_risk_score(&RiskInput {
        is_new_ip,
        utc_hour: now.and_utc().hour(),
        login_attempts: params.login_attempts,
      });
      risk_score = score;
      risk_detail = detail;
    }

    if let Err(e) = db
      .execute_raw(Statement::from_sql_and_values(
        sea_orm::DatabaseBackend::MySql,
        r#"INSERT INTO mon_logininfor
          (user_name, ipaddr, browser, os, status, msg, login_time, risk_score, risk_detail)
        VALUES (?, ?, ?, ?, ?, ?, UTC_TIMESTAMP(), ?, ?)"#,
        [
          params.username.into(),
          params.ip.into(),
          browser.into(),
          os.into(),
          params.status.into(),
          params.msg.into(),
          (risk_score as i32).into(),
          risk_detail.clone().into(),
        ],
      ))
      .await
    {
      warn!("写入登录日志失败: {e}");
    }

    LoginLogResult {
      risk_score,
      risk_detail,
    }
  }
}

// ========== DB 查询辅助 ==========

async fn query_known_ip(
  db: &DatabaseConnection,
  username: &str,
  ip: &str,
) -> Result<bool, sea_orm::DbErr> {
  let rows = db
    .query_all_raw(Statement::from_sql_and_values(
      sea_orm::DatabaseBackend::MySql,
      r#"SELECT 1 FROM mon_logininfor
         WHERE user_name = ? AND status = '0' AND ipaddr = ?
         LIMIT 1"#,
      [username.into(), ip.into()],
    ))
    .await?;
  Ok(!rows.is_empty())
}

// User-Agent 解析
fn parse_user_agent(ua: &str) -> (String, String) {
  let result = woothee::parser::Parser::new().parse(ua);
  match result {
    Some(r) => (r.name.to_string(), r.os.to_string()),
    None => ("Unknown".to_string(), "Unknown".to_string()),
  }
}
