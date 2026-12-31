use std::convert::Infallible;
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use axum::extract::{Extension, State};
use axum::http::{HeaderMap, header::AUTHORIZATION};
use axum::response::{IntoResponse, Response, Sse, sse::Event};
use fred::prelude::*;
use serde_json::{Map, Value};
use tokio::sync::{mpsc, watch};
use tokio_stream::wrappers::ReceiverStream;

use qadmin_core::error::{AppError, AppResult, IntoCacheError};
use qadmin_core::redis_keys;
use qadmin_infra::app_state::AppState;
use qadmin_middleware::auth_cache::load_admin_permission_cache;
use qadmin_middleware::jwt_auth::{SessionTimes, validate_session};

use crate::mon_dashboard_handler::snapshot;

type Snapshot = Option<Arc<Map<String, Value>>>;

// 一个路由实例共享一个采样器;最后一个页面关闭后停止采样。
#[derive(Clone, Default)]
pub struct DashboardFeed(Arc<Mutex<Option<watch::Sender<Snapshot>>>>);

impl DashboardFeed {
  fn subscribe(&self, state: AppState) -> watch::Receiver<Snapshot> {
    let mut active = self.0.lock().unwrap();
    if let Some(sender) = active.as_ref().filter(|sender| !sender.is_closed()) {
      return sender.subscribe();
    }
    let (sender, receiver) = watch::channel(None);
    *active = Some(sender.clone());
    tokio::spawn(async move {
      loop {
        let value = tokio::select! {
          _ = sender.closed() => break,
          value = snapshot(&state) => value,
        };
        match value {
          Ok(snapshot) => match serde_json::to_value(snapshot) {
            Ok(Value::Object(data)) => {
              let data = Arc::new(data);
              sender.send_if_modified(|previous| {
                if previous.as_ref().is_some_and(|value| **value == *data) {
                  return false;
                }
                *previous = Some(data);
                true
              });
            }
            result => tracing::error!(?result, "dashboard snapshot encoding failed"),
          },
          Err(error) => {
            tracing::error!(%error, "dashboard snapshot collection failed");
          }
        }
        tokio::select! {
          _ = sender.closed() => break,
          _ = tokio::time::sleep(Duration::from_secs(5)) => {},
        }
      }
    });
    receiver
  }
}

fn patch(
  previous: Option<&Map<String, Value>>,
  current: &Map<String, Value>,
) -> Map<String, Value> {
  current
    .iter()
    .filter(|(key, value)| previous.and_then(|old| old.get(*key)) != Some(*value))
    .map(|(key, value)| (key.clone(), value.clone()))
    .collect()
}

async fn authorized(state: &AppState, token: &str, permission: &str, allow_slide: bool) -> AppResult<SessionTimes> {
  let (user, times) = validate_session(state, token, allow_slide).await?;
  let raw: Option<String> = state
    .redis
    .get(redis_keys::admin_permissions(user.user_id))
    .await
    .cache_err()?;
  let permissions: Vec<String> = if let Some(raw) = raw {
    serde_json::from_str(&raw).map_err(|_| AppError::Unauthorized("登录状态已过期".into()))?
  } else {
    load_admin_permission_cache(state, user.user_id)
      .await?
      .permissions
  };
  if permissions
    .iter()
    .any(|value| value == "*:*:*" || value == permission)
  {
    Ok(times)
  } else {
    Err(AppError::Forbidden("暂无权限访问，请联系管理员".into()))
  }
}

pub async fn stream(
  State(state): State<AppState>,
  Extension(feed): Extension<DashboardFeed>,
  headers: HeaderMap,
) -> AppResult<Response> {
  stream_response(state, feed, headers, false).await
}

pub async fn worker_stream(
  State(state): State<AppState>,
  Extension(feed): Extension<DashboardFeed>,
  headers: HeaderMap,
) -> AppResult<Response> {
  stream_response(state, feed, headers, true).await
}

fn worker_sections(current: &Map<String, Value>) -> Map<String, Value> {
  current.iter().filter(|(key, _)| *key == "cluster").map(|(key, value)| (key.clone(), value.clone())).collect()
}

async fn stream_response(state: AppState, feed: DashboardFeed, headers: HeaderMap, worker_only: bool) -> AppResult<Response> {
  let permission = if worker_only { "monitor:resource:list" } else { "monitor:dashboard:query" };
  let token = headers
    .get(AUTHORIZATION)
    .and_then(|value| value.to_str().ok())
    .and_then(|value| value.strip_prefix("Bearer "))
    .ok_or_else(|| AppError::Unauthorized("登录状态已过期".into()))?
    .to_owned();
  let times = authorized(&state, &token, permission, false).await?;
  let remaining = times.remaining();
  let touch_interval = times.touch_interval();
  let mut snapshots = feed.subscribe(state.clone());
  let (sender, receiver) = mpsc::channel::<Result<Event, Infallible>>(1);
  tokio::spawn(async move {
    let expiry = tokio::time::sleep(remaining);
    tokio::pin!(expiry);
    let mut heartbeat = tokio::time::interval(Duration::from_secs(15));
    let mut last_touch = Instant::now();
    heartbeat.tick().await;
    let mut previous: Option<Arc<Map<String, Value>>> = None;
    loop {
      let latest = snapshots.borrow_and_update().clone();
      let event = if let Some(current) = latest {
        let current = if worker_only { Arc::new(worker_sections(&current)) } else { current };
        let changes = patch(previous.as_deref(), &current);
        if changes.is_empty() {
          None
        } else {
          let event = Event::default()
            .event(if previous.is_some() {
              "patch"
            } else {
              "snapshot"
            })
            .json_data(changes);
          previous = Some(current);
          match event {
            Ok(event) => Some(event),
            Err(error) => {
              tracing::error!(%error, "dashboard event encoding failed");
              break;
            }
          }
        }
      } else {
        None
      };
      if let Some(event) = event {
        let result = tokio::select! {
          _ = sender.closed() => break,
          _ = &mut expiry => break,
          result = authorized(&state, &token, permission, false) => result,
        };
        if result.is_err() {
          break;
        }
        tokio::select! {
          _ = &mut expiry => break,
          result = tokio::time::timeout(Duration::from_secs(30), sender.send(Ok(event))) => {
            if !matches!(result, Ok(Ok(()))) { break; }
          }
        }
      }
      tokio::select! {
        _ = sender.closed() => break,
        _ = &mut expiry => break,
        changed = snapshots.changed() => { if changed.is_err() { break; } },
        _ = heartbeat.tick() => {
          let due = last_touch.elapsed() >= touch_interval;
          if authorized(&state, &token, permission, due).await.is_err() { break; }
          if due { last_touch = Instant::now(); }
          tokio::select! {
            _ = &mut expiry => break,
            result = tokio::time::timeout(Duration::from_secs(30), sender.send(Ok(Event::default().comment("heartbeat")))) => {
              if !matches!(result, Ok(Ok(()))) { break; }
            }
          }
        }
      }
    }
  });
  let mut response = Sse::new(ReceiverStream::new(receiver)).into_response();
  response
    .headers_mut()
    .insert("cache-control", "no-cache, no-transform".parse().unwrap());
  response
    .headers_mut()
    .insert("x-accel-buffering", "no".parse().unwrap());
  Ok(response)
}

#[cfg(test)]
mod tests {
  use super::*;
  use serde_json::json;

  #[test]
  fn only_changed_sections_are_sent_and_slow_clients_resync_from_last_sent_state() {
    let first = json!({"server": {"cpu": 1}, "process": {"rss": 20}})
      .as_object()
      .unwrap()
      .clone();
    let latest = json!({"server": {"cpu": 2}, "process": {"rss": 21}})
      .as_object()
      .unwrap()
      .clone();
    assert_eq!(patch(None, &first), first);
    assert!(patch(Some(&first), &first).is_empty());
    assert_eq!(patch(Some(&first), &latest), latest);
    let mut changed = latest.clone();
    changed.insert("server".into(), json!({"cpu": 3}));
    assert_eq!(
      patch(Some(&latest), &changed),
      json!({"server": {"cpu": 3}}).as_object().unwrap().clone()
    );
  }

  #[test]
  fn worker_stream_excludes_dashboard_sections_and_resends_cluster_after_reconnect() {
    let first = json!({
      "cluster": {"workers": [{"id": "worker_a", "cpu": 10}], "totalWorkers": 1},
      "server": {"hostname": "private_host"},
      "mysql": {"connections": 7},
      "redis": {"dbSize": 9},
      "process": {"rss": 20}
    })
    .as_object()
    .unwrap()
    .clone();
    let worker_first = worker_sections(&first);
    assert_eq!(worker_first.len(), 1);
    assert_eq!(worker_first.get("cluster"), first.get("cluster"));
    assert_eq!(patch(None, &worker_first), worker_first);

    let mut dashboard_only_change = first.clone();
    dashboard_only_change.insert("mysql".into(), json!({"connections": 8}));
    dashboard_only_change.insert("process".into(), json!({"rss": 21}));
    assert!(patch(Some(&worker_first), &worker_sections(&dashboard_only_change)).is_empty());

    let mut next = dashboard_only_change;
    next.insert("cluster".into(), json!({"workers": [], "totalWorkers": 0}));
    let worker_next = worker_sections(&next);
    assert_eq!(patch(Some(&worker_first), &worker_next), worker_next);
    assert_eq!(patch(None, &worker_next), worker_next);
  }
}
