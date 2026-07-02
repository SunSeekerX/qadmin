use std::sync::LazyLock;

use serde::{Deserialize, Serialize};
use tokio::sync::broadcast;

// 进程内事件总线，对齐 NestJS app_events（解耦 notify 发送与 websocket 推送）。
// notify 发布 NotifyPayload，websocket 启用时订阅；无订阅者时 send 返回 Err 自然 no-op。

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct NotifyPayload {
  #[serde(rename = "userId")]
  pub user_id: i64,
  pub content: String,
}

static NOTIFY_BUS: LazyLock<broadcast::Sender<NotifyPayload>> = LazyLock::new(|| {
  let (tx, _rx) = broadcast::channel(1024);
  tx
});

// 发布站内信事件（notify service 调用，fire-and-forget）
pub fn emit_notify(payload: NotifyPayload) {
  let _ = NOTIFY_BUS.send(payload);
}

// 订阅站内信事件（websocket 启用时调用）
pub fn subscribe_notify() -> broadcast::Receiver<NotifyPayload> {
  NOTIFY_BUS.subscribe()
}
