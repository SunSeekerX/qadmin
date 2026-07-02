# 进程内事件总线，解耦业务模块与可选基础设施（如 WebSocket 推送），对齐 NestJS app_events.ts
# 发送方：emit('notify', {'userId': uid, 'content': text})
# 订阅方（如 WebSocket 服务，启用时才订阅）：on('notify', handler)
# 未启用 WebSocket 时事件无人订阅，自然 no-op，不产生耦合
from collections import defaultdict
from typing import Callable

_handlers: dict[str, list[Callable[[dict], None]]] = defaultdict(list)


# 注册事件处理器（订阅方启用时调用）
def on(event: str, handler: Callable[[dict], None]) -> None:
    _handlers[event].append(handler)


# 触发事件，同步调用所有处理器；处理器异常不影响发送方主流程
def emit(event: str, payload: dict) -> None:
    for handler in _handlers.get(event, []):
        try:
            handler(payload)
        except Exception as e:
            import traceback

            traceback.print_exc()
            print(f"[app_events] 处理器异常 event={event}: {e}")
