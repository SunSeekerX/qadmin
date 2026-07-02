import { EventEmitter } from 'events'

// 进程内事件总线，解耦业务模块与可选基础设施（如 WebSocket 推送）
// 发送方：appEvents.emit('notify', { userId, content })
// 订阅方（如 WebsocketService，启用时才订阅）：appEvents.on('notify', handler)
// 未启用 WebSocket 时事件无人订阅，自然 no-op，不产生耦合
export const appEvents = new EventEmitter()
