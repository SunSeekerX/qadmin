package events

import "sync"

// 进程内事件总线，对齐 NestJS app_events。
// 解耦业务模块与可选基础设施（如 WebSocket 推送）：notify 发，websocket 订阅；无订阅时自然 no-op。

// NotifyPayload 站内信事件载荷
type NotifyPayload struct {
	UserID  int    `json:"userId"`
	Content string `json:"content"`
}

var (
	mu             sync.RWMutex
	notifyHandlers []func(NotifyPayload)
)

// OnNotify 订阅站内信事件（websocket 启用时调用）
func OnNotify(handler func(NotifyPayload)) {
	mu.Lock()
	defer mu.Unlock()
	notifyHandlers = append(notifyHandlers, handler)
}

// EmitNotify 发布站内信事件（notify service 调用，fire-and-forget）
func EmitNotify(payload NotifyPayload) {
	mu.RLock()
	handlers := notifyHandlers
	mu.RUnlock()
	for _, h := range handlers {
		go func(handler func(NotifyPayload)) {
			defer func() { _ = recover() }()
			handler(payload)
		}(h)
	}
}
