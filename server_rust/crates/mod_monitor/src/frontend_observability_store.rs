use super::*;
use fred::types::{ClusterHash, CustomCommand};
use sea_orm::QuerySelect;

pub(super) struct Runtime {
  pub state: AppState,
  pub client: reqwest::Client,
  pub config: tokio::sync::Mutex<Option<(i64, Config)>>,
  pub stop: tokio::sync::Notify,
  pub task: std::sync::Mutex<Option<tokio::task::JoinHandle<()>>>,
}
pub(super) fn num(v: &Value, k: &str) -> f64 {
  v[k]
    .as_f64()
    .or_else(|| v[k].as_str().and_then(|s| s.parse().ok()))
    .unwrap_or(0.0)
}
pub(super) fn string<'a>(v: &'a Value, k: &str) -> &'a str {
  v[k].as_str().unwrap_or("")
}
pub(super) fn scalar(v: &Value) -> String {
  v.as_str().map(str::to_owned).unwrap_or_else(|| {
    if v.is_number() {
      v.to_string()
    } else {
      String::new()
    }
  })
}
pub(super) fn params(values: &[(&str, String)]) -> Vec<(String, String)> {
  values
    .iter()
    .map(|(k, v)| ((*k).to_owned(), v.clone()))
    .collect()
}
pub(super) async fn eval(
  r: &Runtime,
  script: &str,
  keys: Vec<String>,
  args: Vec<String>,
) -> AppResult<i64> {
  r.state
    .redis
    .eval(script, keys, args)
    .await
    .map_err(|e| AppError::Cache(e.to_string()))
}
pub(super) async fn redis(r: &Runtime, suffix: &str, mut args: Vec<String>) -> AppResult<Value> {
  let command = args.remove(0);
  args.insert(0, key(suffix));
  let cmd = CustomCommand::new(command, ClusterHash::FirstKey, false);
  let result: fred::types::Value = r
    .state
    .redis
    .custom(cmd, args)
    .await
    .map_err(|e| AppError::Cache(e.to_string()))?;
  Ok(redis_value(result))
}
fn redis_value(v: fred::types::Value) -> Value {
  use fred::types::Value as R;
  match v {
    R::Null => Value::Null,
    R::Integer(n) => json!(n),
    R::Double(n) => json!(n),
    R::Boolean(n) => json!(n),
    R::String(s) => json!(s.to_string()),
    R::Bytes(s) => json!(String::from_utf8_lossy(&s).to_string()),
    R::Array(a) => Value::Array(a.into_iter().map(redis_value).collect()),
    R::Map(m) => Value::Array(
      m.inner()
        .into_iter()
        .flat_map(|(k, v)| [json!(k.as_str_lossy()), redis_value(v)])
        .collect(),
    ),
    _ => json!(format!("{v:?}")),
  }
}
pub(super) async fn execute(
  r: &Runtime,
  sql: &str,
  p: &[(String, String)],
  body: Option<String>,
) -> AppResult<String> {
  let cfg = r
    .state
    .config
    .clickhouse
    .as_ref()
    .ok_or_else(|| AppError::ServiceUnavailable("ClickHouse未配置".into()))?;
  let mut args = params(&[
    ("database", cfg.database.clone()),
    ("date_time_input_format", "best_effort".into()),
    ("output_format_json_quote_64bit_integers", "0".into()),
  ]);
  for (k, v) in p {
    args.push((format!("param_{k}"), v.clone()))
  }
  let request = if let Some(body) = body {
    args.push(("query".into(), sql.into()));
    r.client.post(&cfg.url).query(&args).body(body)
  } else {
    r.client.post(&cfg.url).query(&args).body(sql.to_owned())
  };
  let request = request
    .basic_auth(&cfg.user, Some(&cfg.password))
    .build()
    .map_err(|e| AppError::Internal(e.to_string()))?;
  let response =
    qadmin_infra::http_client::logged_send(&r.client, request, "FrontendObservability")
      .await
      .map_err(|e| {
        tracing::error!("前端性能CH请求失败: {e:?}");
        AppError::ServiceUnavailable("性能存储暂不可用".into())
      })?;
  let status = response.status();
  let body = response
    .text()
    .await
    .map_err(|e| AppError::ServiceUnavailable(e.to_string()))?;
  if !status.is_success() {
    tracing::error!("前端性能CH查询失败 {status}: {body}");
    return Err(AppError::ServiceUnavailable("性能存储暂不可用".into()));
  }
  Ok(body)
}
pub(super) async fn query(r: &Runtime, sql: &str, p: &[(String, String)]) -> AppResult<Vec<Value>> {
  execute(r, &format!("{sql} FORMAT JSONEachRow"), p, None)
    .await?
    .lines()
    .filter(|s| !s.is_empty())
    .map(|s| serde_json::from_str(s).map_err(|e| AppError::Internal(e.to_string())))
    .collect()
}
pub(super) async fn insert(r: &Runtime, table: &str, rows: &[Value]) -> AppResult<()> {
  if rows.is_empty() {
    return Ok(());
  }
  execute(
    r,
    &format!("INSERT INTO {table} FORMAT JSONEachRow"),
    &vec![],
    Some(
      rows
        .iter()
        .map(Value::to_string)
        .collect::<Vec<_>>()
        .join("\n"),
    ),
  )
  .await?;
  Ok(())
}
pub(super) fn filters(q: &rules::Query, p: &mut Vec<(String, String)>) -> String {
  let mut clauses = vec![];
  for k in [
    "project",
    "app",
    "environment",
    "route",
    "action",
    "metric",
    "release",
    "device",
    "browser",
  ] {
    if let Some(v) = q.values.get(k).filter(|s| !s.is_empty()) {
      p.push((k.into(), v.clone()));
      clauses.push(format!("`{k}`={{{k}:String}}"))
    }
  }
  if let Some(v) = q.values.get("pageSize") {
    p.push(("pageSize".into(), v.clone()));
    clauses.push("page_size={pageSize:UInt16}".into())
  }
  if clauses.is_empty() {
    "1".into()
  } else {
    clauses.join(" AND ")
  }
}
pub(super) async fn events(r: &Runtime, q: &rules::Query) -> AppResult<Value> {
  if q.hours > 720 || !["", "occurredAt", "value"].contains(&q.sort.as_str()) {
    return Err(invalid("明细范围或排序无效"));
  }
  let now = Utc::now().timestamp_millis();
  let mut p = params(&[
    ("start", iso(now - q.hours as i64 * 3600000)),
    ("end", iso(now)),
    ("limit", q.limit.to_string()),
    ("offset", ((q.page - 1) * q.limit).to_string()),
  ]);
  let mut filter = format!(
    "{} AND occurred_at>=parseDateTime64BestEffort({{start:String}}) AND occurred_at<=parseDateTime64BestEffort({{end:String}})",
    filters(q, &mut p)
  );
  if let Some(s) = q.values.get("sampleClass").filter(|s| !s.is_empty()) {
    filter.push_str(" AND sample_class={sampleClass:String}");
    p.push(("sampleClass".into(), s.clone()))
  }
  let order = if q.order == "asc" { "ASC" } else { "DESC" };
  let sort = if q.sort == "value" {
    "value"
  } else {
    "occurred_at"
  };
  let rows=query(r,&format!("SELECT payload,project,app,environment,release,session_id AS sessionId FROM mon_frontend_event FINAL WHERE {filter} ORDER BY {sort} {order},occurred_at {order},id {order},project,app,environment LIMIT {{limit:UInt32}} OFFSET {{offset:UInt32}}"),&p).await?;
  let totals = query(
    r,
    &format!("SELECT count() AS total FROM mon_frontend_event FINAL WHERE {filter}"),
    &p,
  )
  .await?;
  let rows = rows
    .into_iter()
    .map(|row| {
      let mut event: Value = serde_json::from_str(string(&row, "payload"))
        .map_err(|e| AppError::Internal(e.to_string()))?;
      for k in ["project", "app", "environment", "release", "sessionId"] {
        event[k] = row[k].clone()
      }
      Ok(event)
    })
    .collect::<AppResult<Vec<_>>>()?;
  Ok(json!({"rows":rows,"total":totals.first().map(|r|num(r,"total")).unwrap_or(0.0)as u64}))
}
fn quantile_sql(f: f64) -> String {
  let bucket = format!(
    "histogram.1[indexOf(arrayCumSum(histogram.2),arrayFirst(x -> x >= ceil(count*{f}),arrayCumSum(histogram.2)))]"
  );
  format!("least(max,if({bucket}=0,0,(pow(1.01,{bucket})-1)/if(metric='CLS',1000,1)))")
}
fn percentiles() -> String {
  format!(
    "{} AS p50,{} AS p75,{} AS p95",
    quantile_sql(0.5),
    quantile_sql(0.75),
    quantile_sql(0.95)
  )
}
fn aggregate(source: &str, group: &str) -> String {
  format!(
    "SELECT {group},sum(n) AS count,sum(failures) AS errorCount,max(maximum) AS max,sumMap(buckets,counts) AS histogram FROM ({source}) GROUP BY {group}"
  )
}
fn numeric(mut row: Value) -> Value {
  if let Some(v) = row.as_object_mut().unwrap().remove("hourLabel") {
    row["hour"] = v;
  }
  for k in ["count", "errorCount", "pageSize", "poorCount"] {
    if !row[k].is_null() {
      row[k] = json!(num(&row, k) as u64)
    }
  }
  if let Some(v) = row.as_object_mut().unwrap().remove("page_size") {
    row["pageSize"] = v
  }
  if string(&row, "metric") != "http" {
    row["errorCount"] = Value::Null;
    row["errorRate"] = Value::Null
  } else {
    row["errorRate"] = json!(num(&row, "errorCount") / num(&row, "count"))
  }
  row
}
pub(super) async fn summary(r: &Runtime, q: &rules::Query) -> AppResult<Value> {
  if ![
    "",
    "p75",
    "p95",
    "count",
    "max",
    "poorCount",
    "errorCount",
    "errorRate",
    "pageSize",
  ]
  .contains(&q.sort.as_str())
  {
    return Err(invalid("汇总排序无效"));
  }
  let c = config(r).await?;
  let end = Utc::now().timestamp() / 3600 * 3600;
  let mut p = params(&[
    ("startHour", (end - q.hours as i64 * 3600).to_string()),
    ("endHour", end.to_string()),
    ("limit", q.limit.to_string()),
    ("offset", ((q.page - 1) * q.limit).to_string()),
  ]);
  let d = dims();
  let fields = DIMENSIONS
    .iter()
    .map(|k| format!("h.`{k}` AS `{k}`"))
    .collect::<Vec<_>>()
    .join(",");
  let filter = filters(q, &mut p);
  let source = format!(
    "SELECT h.hour AS hour,{fields},h.count AS n,h.error_count AS failures,h.maximum AS maximum,h.buckets AS buckets,h.counts AS counts FROM mon_frontend_hourly AS h FINAL INNER JOIN (SELECT hour,revision FROM mon_frontend_hour_commit FINAL WHERE hour>=toDateTime({{startHour:UInt32}},'UTC') AND hour<=toDateTime({{endHour:UInt32}},'UTC')) AS c ON h.hour=c.hour AND h.revision=c.revision WHERE h.hour>=toDateTime({{startHour:UInt32}},'UTC') AND h.hour<=toDateTime({{endHour:UInt32}},'UTC') AND {filter}"
  );
  let grouped = aggregate(&source, &d);
  let mut cases = vec![];
  for (i, (metric, threshold)) in c.alerts.thresholds.iter().enumerate() {
    let name = format!("threshold{i}");
    cases.push(format!("metric='{metric}',{{{name}:Float64}}"));
    p.push((name, threshold.to_string()));
  }
  let threshold = if cases.is_empty() {
    "1e100".into()
  } else {
    format!("multiIf({},1e100)", cases.join(","))
  };
  let poor = format!(
    "arraySum(arrayMap((bucket,n) -> if(least(max,if(bucket=0,0,(pow(1.01,bucket)-1)/if(metric='CLS',1000,1)))>{threshold},n,0),histogram.1,histogram.2)) AS poorCount"
  );
  let sort = match q.sort.as_str() {
    "" => "p95",
    "pageSize" => "page_size",
    s => s,
  };
  let order = if q.order == "asc" { "ASC" } else { "DESC" };
  let rows=query(r,&format!("SELECT {d},count,errorCount,if(metric='http',errorCount/count,NULL) AS errorRate,max,{},{poor} FROM ({grouped}) ORDER BY {sort} {order},{d} LIMIT {{limit:UInt32}} OFFSET {{offset:UInt32}}",percentiles()),&p).await?;
  let totals = query(r, &format!("SELECT count() AS total FROM ({grouped})"), &p).await?;
  let trend=query(r,&format!("SELECT project,app,environment,page_size,formatDateTime(hour,'%Y-%m-%dT%H:%i:%SZ','UTC') AS hourLabel,metric,count,errorCount,{} FROM ({}) ORDER BY hour,project,app,environment,metric,page_size LIMIT 60001",percentiles(),aggregate(&source,"project,app,environment,page_size,hour,metric")),&p).await?;
  let releases=query(r,&format!("SELECT project,app,environment,page_size,release,metric,count,errorCount,{} FROM ({}) ORDER BY count DESC,project,app,environment,release,metric,page_size LIMIT 201",percentiles(),aggregate(&source,"project,app,environment,page_size,release,metric")),&p).await?;
  let pending = redis(r, "dirty", vec!["ZCARD".into()]).await?;
  let errors = redis(r, "rollup_errors", vec!["HGETALL".into()]).await?;
  let mut error_rows = vec![];
  for pair in errors.as_array().unwrap_or(&vec![]).chunks(2) {
    if pair.len() == 2 {
      if let Some(h) = pair[0].as_str().and_then(|s| s.parse::<i64>().ok()) {
        error_rows.push(json!({"hour":iso(h*1000),"error":pair[1]}))
      }
    }
  }
  error_rows.sort_by(|a, b| string(b, "hour").cmp(string(a, "hour")));
  Ok(
    json!({"rows":rows.into_iter().map(numeric).collect::<Vec<_>>(),"total":totals.first().map(|r|num(r,"total")).unwrap_or(0.0)as u64,"trend":trend.iter().take(60000).cloned().map(numeric).collect::<Vec<_>>(),"releases":releases.iter().take(200).cloned().map(numeric).collect::<Vec<_>>(),"alerts":alerts(r,&c,Some(q)).await?.into_iter().filter(|r|string(r,"state")=="breach").collect::<Vec<_>>(),"capabilities":{"rawRetentionDays":30,"hourlyRetentionDays":180,"rawMaxHours":720,"histogramRelativeError":0.01,"histogramResolutionMs":0.01,"clsResolution":0.00001,"source":"hourly_baseline","aggregationIntervalSeconds":10,"aggregationLagSeconds":null,"pendingHours":pending,"trendTruncated":trend.len()>60000,"releaseTruncated":releases.len()>200,"rollupErrors":error_rows,"timeRange":"utc_hour_buckets"}}),
  )
}

pub(super) async fn publish_alerts(r: &Runtime, token: &str) -> AppResult<()> {
  let c = config(r).await?;
  if !c.enabled || !c.alerts.enabled {
    return Ok(());
  }
  let signature = format!(
    "{};{};{};{};{};{}",
    c.alerts.enabled,
    c.alerts.window_minutes,
    c.alerts.min_samples,
    c.alerts.consecutive_windows,
    c.alerts
      .thresholds
      .iter()
      .map(|(k, v)| format!("{k}={v}"))
      .collect::<Vec<_>>()
      .join(","),
    {
      let mut p = c
        .projects
        .iter()
        .filter(|p| p.enabled)
        .map(|p| p.id.clone())
        .collect::<Vec<_>>();
      p.sort();
      p.join(",")
    }
  );
  let state_round = format!(
    "{}:{}",
    digest(&signature),
    Utc::now().timestamp() / (c.alerts.window_minutes as i64 * 60)
  );
  let revision = redis(r, "revision", vec!["GET".into()]).await?;
  let round = format!("{state_round}:{}", revision.as_str().unwrap_or("0"));
  if redis(r, "alert_round", vec!["GET".into()]).await? == json!(round) {
    return Ok(());
  }
  for row in alerts(r, &c, None).await? {
    if eval(r,"if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('EXPIRE',KEYS[1],60) end return 0",vec![key("lease")],vec![token.into()]).await?==0{return Ok(())}
    let id = digest(&alert_identity(&row))[..32].to_string();
    let prefix = format!("{state_round}:{}:", string(&row, "state"));
    let previous = redis(r, "alert_states", vec!["HGET".into(), id.clone()]).await?;
    if previous.as_str().unwrap_or("").starts_with(&prefix) {
      continue;
    }
    let old = alert_entity::Entity::find_by_id(id.clone())
      .one(&r.state.db_admin)
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;
    if old.is_some() || string(&row, "state") == "breach" {
      let active = alert_entity::ActiveModel {
        id: Set(id.clone()),
        state: Set(string(&row, "state").to_owned()),
        payload: Set(row.clone()),
        updated_at: Set(Utc::now().naive_utc()),
      };
      alert_entity::Entity::insert(active)
        .on_conflict(
          sea_orm::sea_query::OnConflict::column(alert_entity::Column::Id)
            .update_columns([
              alert_entity::Column::State,
              alert_entity::Column::Payload,
              alert_entity::Column::UpdatedAt,
            ])
            .to_owned(),
        )
        .exec(&r.state.db_admin)
        .await
        .map_err(|e| AppError::Database(e.to_string()))?;
    }
    redis(
      r,
      "alert_states",
      vec![
        "HSET".into(),
        id,
        format!("{prefix}{}", Utc::now().timestamp()),
      ],
    )
    .await?;
    redis(
      r,
      "alert_states",
      vec!["EXPIRE".into(), (31 * 86400).to_string()],
    )
    .await?;
  }
  eval(r,"if redis.call('GET',KEYS[1])==ARGV[1] then redis.call('SET',KEYS[2],ARGV[2],'EX',86400); return 1 end return 0",vec![key("lease"),key("alert_round")],vec![token.into(),round]).await?;
  let ids = alert_entity::Entity::find()
    .filter(alert_entity::Column::State.eq("healthy"))
    .filter(
      alert_entity::Column::UpdatedAt.lt((Utc::now() - chrono::Duration::days(30)).naive_utc()),
    )
    .limit(1000)
    .all(&r.state.db_admin)
    .await
    .map_err(|e| AppError::Database(e.to_string()))?
    .into_iter()
    .map(|r| r.id)
    .collect::<Vec<_>>();
  if !ids.is_empty() {
    alert_entity::Entity::delete_many()
      .filter(alert_entity::Column::Id.is_in(ids))
      .exec(&r.state.db_admin)
      .await
      .map_err(|e| AppError::Database(e.to_string()))?;
  }
  Ok(())
}
mod alert_entity {
  use sea_orm::entity::prelude::*;
  #[derive(Clone, Debug, PartialEq, DeriveEntityModel)]
  #[sea_orm(table_name = "mon_frontend_alert")]
  pub struct Model {
    #[sea_orm(primary_key, auto_increment = false)]
    pub id: String,
    pub state: String,
    pub payload: Json,
    pub updated_at: DateTime,
  }
  #[derive(Copy, Clone, Debug, EnumIter, DeriveRelation)]
  pub enum Relation {}
  impl ActiveModelBehavior for ActiveModel {}
}
pub(super) async fn alert_list(r: &Runtime, q: &rules::Query) -> AppResult<Value> {
  let mut condition = sea_orm::Condition::all();
  for k in [
    "project",
    "app",
    "environment",
    "route",
    "action",
    "metric",
    "release",
    "device",
    "browser",
  ] {
    if let Some(v) = q.values.get(k).filter(|v| !v.is_empty()) {
      condition = condition.add(sea_orm::sea_query::Expr::cust_with_values(
        format!("JSON_UNQUOTE(JSON_EXTRACT(`payload`,'$.{k}'))=?"),
        [v.clone()],
      ));
    }
  }
  if let Some(v) = q.values.get("state").filter(|v| !v.is_empty()) {
    if !["healthy", "breach"].contains(&v.as_str()) {
      return Err(invalid("告警状态无效"));
    }
    condition = condition.add(alert_entity::Column::State.eq(v));
  }
  if let Some(v) = q.values.get("pageSize") {
    condition = condition.add(sea_orm::sea_query::Expr::cust_with_values(
      "JSON_UNQUOTE(JSON_EXTRACT(`payload`,'$.pageSize'))=?",
      [v.clone()],
    ));
  }
  use sea_orm::{PaginatorTrait, QueryOrder, QuerySelect};
  let total = alert_entity::Entity::find()
    .filter(condition.clone())
    .count(&r.state.db_admin)
    .await
    .map_err(|e| AppError::Database(e.to_string()))?;
  let rows = alert_entity::Entity::find()
    .filter(condition)
    .order_by_desc(alert_entity::Column::UpdatedAt)
    .order_by_asc(alert_entity::Column::Id)
    .offset(((q.page - 1) * q.limit) as u64)
    .limit(q.limit as u64)
    .all(&r.state.db_admin)
    .await
    .map_err(|e| AppError::Database(e.to_string()))?;
  Ok(
    json!({"total":total,"rows":rows.into_iter().map(|r|{let mut p=r.payload;p["id"]=json!(r.id);p["updatedAt"]=json!(r.updated_at.and_utc().to_rfc3339_opts(chrono::SecondsFormat::Millis,true));p}).collect::<Vec<_>>() }),
  )
}
