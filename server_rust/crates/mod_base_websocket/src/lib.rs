// 原生 WebSocket 推送，对齐 NestJS WebsocketService。
// 握手用 JWT 认证（token 取 query ?token= 或 sec-websocket-protocol），维护 userId→连接集合做定向推送。
// 局限：连接注册为单实例内存态，多实例定向推送需自行接 Redis 广播。
// 启用：WEBSOCKET_ENABLE=true（默认关闭）。
use std::collections::HashMap;
use std::sync::{Arc, LazyLock, Mutex};

use axum::extract::ws::{Message, WebSocket, WebSocketUpgrade};
use axum::extract::{Query, State};
use axum::response::Response;
use axum::routing::get;
use axum::Router;
use futures_util::{SinkExt, StreamExt};
use serde::Deserialize;
use tokio::sync::mpsc;

use qadmin_core::app_events::{self, NotifyPayload};
use qadmin_core::auth::CurrentUser;
use qadmin_core::error::AppError;
use qadmin_infra::app_state::AppState;
use qadmin_middleware::jwt_auth::{SessionTimes, validate_session};
use qadmin_mod_base_tenant::{tenant_context, tenant_service::TenantService};

pub fn is_enabled() -> bool {
  std::env::var("WEBSOCKET_ENABLE").map(|v| v == "true").unwrap_or(false)
}

// 连接注册表：userId → 每条连接的发送端
type ConnId = u64;
struct Registry {
  next_id: ConnId,
  // userId → (connId → sender)
  users: HashMap<i64, HashMap<ConnId, mpsc::UnboundedSender<String>>>,
}

static REGISTRY: LazyLock<Arc<Mutex<Registry>>> = LazyLock::new(|| {
  Arc::new(Mutex::new(Registry { next_id: 0, users: HashMap::new() }))
});

fn register(user_id: i64, tx: mpsc::UnboundedSender<String>) -> ConnId {
  let mut reg = REGISTRY.lock().unwrap();
  reg.next_id += 1;
  let id = reg.next_id;
  reg.users.entry(user_id).or_default().insert(id, tx);
  id
}

fn unregister(user_id: i64, conn_id: ConnId) {
  let mut reg = REGISTRY.lock().unwrap();
  if let Some(conns) = reg.users.get_mut(&user_id) {
    conns.remove(&conn_id);
    if conns.is_empty() {
      reg.users.remove(&user_id);
    }
  }
}

// 推送给指定用户的所有连接
fn send_to_user(user_id: i64, event: &str, data: serde_json::Value) {
  let payload = serde_json::json!({ "event": event, "data": data }).to_string();
  let reg = REGISTRY.lock().unwrap();
  if let Some(conns) = reg.users.get(&user_id) {
    for tx in conns.values() {
      let _ = tx.send(payload.clone());
    }
  }
}

#[derive(Debug, Deserialize)]
pub struct WsQuery {
  pub token: Option<String>,
}

async fn ws_handler(
  ws: WebSocketUpgrade,
  State(state): State<AppState>,
  Query(q): Query<WsQuery>,
  headers: axum::http::HeaderMap,
) -> Result<Response, AppError> {
  // token 取自连接 URL 的 query（ws://host/ws?token=xxx），兼容从 sec-websocket-protocol 头传（对齐 NestJS extractToken）
  let token = q.token.or_else(|| {
    headers
      .get("sec-websocket-protocol")
      .and_then(|v| v.to_str().ok())
      .map(|s| s.to_string())
  });
  let token = token.ok_or_else(|| AppError::Unauthorized("登录状态已过期".into()))?;
  let (user, times) = authenticate(&state, &token, true).await?;
  Ok(ws.on_upgrade(move |socket| handle_socket(socket, token, state, user.user_id, times)))
}

async fn authenticate(state: &AppState, token: &str, allow_slide: bool) -> Result<(CurrentUser, SessionTimes), AppError> {
  let (user, times) = validate_session(state, token, allow_slide).await?;
  if tenant_context::is_enabled() {
    TenantService::valid_tenant(state, user.tenant_id).await?;
  }
  Ok((user, times))
}

async fn handle_socket(socket: WebSocket, token: String, state: AppState, user_id: i64, times: SessionTimes) {
  let (mut sender, mut receiver) = socket.split();
  let (tx, mut rx) = mpsc::unbounded_channel::<String>();
  let conn_id = register(user_id, tx);
  let remaining = times.remaining();

  // 写任务：把注册表推来的消息发到客户端
  let mut write_task = tokio::spawn(async move {
    let mut heartbeat = tokio::time::interval(times.touch_interval());
    heartbeat.tick().await;
    loop {
      let msg = tokio::select! {
        msg = rx.recv() => if msg.is_none() { break; } else { msg },
        _ = heartbeat.tick() => None,
      };
      if let Err(e) = authenticate(&state, &token, msg.is_none()).await {
        tracing::debug!(error = ?e, user_id, "WebSocket session revoked");
        let _ = sender.send(Message::Close(None)).await;
        break;
      }
      if let Some(msg) = msg && sender.send(Message::Text(msg.into())).await.is_err() {
        break;
      }
    }
  });
  // 读任务：仅检测关闭（本服务只推送，不处理上行）
  let mut read_task = tokio::spawn(async move {
    while let Some(Ok(msg)) = receiver.next().await {
      if matches!(msg, Message::Close(_)) {
        break;
      }
    }
  });

  // 任一任务结束即清理
  tokio::select! {
    _ = tokio::time::sleep(remaining) => { read_task.abort(); write_task.abort(); }
    _ = &mut write_task => { read_task.abort(); }
    _ = &mut read_task => { write_task.abort(); }
  }
  unregister(user_id, conn_id);
}

// 后台任务：订阅 notify 事件 → 定向推送（websocket 启用时启动）
fn spawn_notify_subscriber() {
  let mut rx = app_events::subscribe_notify();
  tokio::spawn(async move {
    loop {
      match rx.recv().await {
        Ok(NotifyPayload { user_id, content }) => {
          send_to_user(user_id, "notify", serde_json::json!({ "content": content }));
        }
        Err(tokio::sync::broadcast::error::RecvError::Lagged(_)) => continue,
        Err(_) => break,
      }
    }
  });
}

// 路由 + 事件订阅，对齐 NestJS WebsocketService。WEBSOCKET_ENABLE=true 时挂 /ws。
pub fn routes(state: AppState) -> Router {
  if !is_enabled() {
    return Router::new();
  }
  spawn_notify_subscriber();
  Router::new().route("/ws", get(ws_handler)).with_state(state)
}
