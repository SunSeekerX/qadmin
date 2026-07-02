# 代理请求/切换日志的 per-process 内存 buffer + 定时 flush（对齐 NestJS ProxyPoolService 的 CH flush）
# buffer 是本进程本地内存，每个 worker flush 自己的 buffer，不需要分布式锁（与 cron leader 选举不同）
# 数据来源：本端健康探测结果（record_request_log，ctx='health_check'）；切换日志留 API+buffer 供数据面/未来扩展
# CH 不可用：flush 整批回填到上限（不超额、不丢顺序、不崩），主流程旁路不受影响
import asyncio
import traceback

from app.infra import clickhouse
from app.libs import utc_now

from app.biz.proxy_pool import proxy_stats_ch

# 上限对齐 NestJS：请求日志 ring 5w，切换日志 buffer 5k；超上限丢弃（不阻塞热路径）
_REQUEST_LOG_RING_LIMIT = 50_000
_SWITCH_LOG_BUFFER_LIMIT = 5_000
# flush 周期（对齐 NestJS @Cron('*/10 * * * * *')）
_FLUSH_INTERVAL = 10

_request_log_ring: list[dict] = []
_switch_log_buffer: list[dict] = []
# 重入保护：上一轮 flush 未完成（CH 慢）时跳过本轮，避免并发写同一 buffer
_is_flushing = False
_task: asyncio.Task | None = None


# 记录一条请求级明细（健康探测结果调用，ctx='health_check'）；超上限丢弃
def record_request_log(proxy_id: int, ctx: str, ok: int, latency_ms: int, error_type: str) -> None:
    if len(_request_log_ring) >= _REQUEST_LOG_RING_LIMIT:
        return
    _request_log_ring.append({"t": int(utc_now().timestamp() * 1000), "pid": proxy_id, "ctx": ctx, "ok": ok, "ms": latency_ms, "et": error_type})


# 记录一条代理切换事件（纯内存 buffer，定时 flush）；event 不含 eventTime，此处补 ISO 毫秒 UTC
# event 形状：{proxyIdFrom,proxyIdTo,contextKey,switchSource,channelId,channelKeyId,reason,detail}
def record_proxy_switch(event: dict) -> None:
    if len(_switch_log_buffer) >= _SWITCH_LOG_BUFFER_LIMIT:
        return
    _switch_log_buffer.append({"eventTime": utc_now().isoformat(timespec="milliseconds") + "Z", **event})


# flush 一轮：摘下整批清空 buffer，分别写 CH；失败回填到上限（两批独立 try）
async def _flush_once() -> None:
    global _is_flushing, _request_log_ring, _switch_log_buffer
    if _is_flushing:
        return
    _is_flushing = True
    try:
        request_batch = _request_log_ring
        _request_log_ring = []
        switch_batch = _switch_log_buffer
        _switch_log_buffer = []

        if request_batch:
            try:
                await proxy_stats_ch.insert_request_logs(request_batch)
            except Exception as e:
                traceback.print_exc()
                print(f"[proxy_stats_buffer] 请求日志 CH flush 失败，回填 {len(request_batch)} 条: {e}")
                _request_log_ring = (request_batch + _request_log_ring)[:_REQUEST_LOG_RING_LIMIT]
        if switch_batch:
            try:
                await proxy_stats_ch.insert_switch_logs(switch_batch)
            except Exception as e:
                traceback.print_exc()
                print(f"[proxy_stats_buffer] 切换日志 CH flush 失败，回填 {len(switch_batch)} 条: {e}")
                _switch_log_buffer = (switch_batch + _switch_log_buffer)[:_SWITCH_LOG_BUFFER_LIMIT]
    finally:
        _is_flushing = False


async def _loop() -> None:
    while True:
        await asyncio.sleep(_FLUSH_INTERVAL)
        try:
            await _flush_once()
        except Exception as e:
            traceback.print_exc()
            print(f"[proxy_stats_buffer] flush 循环异常: {e}")


async def start() -> None:
    global _task
    _task = asyncio.create_task(_loop())
    print("[proxy_stats_buffer] 请求/切换日志 CH flush 循环启动")


async def stop() -> None:
    if _task:
        _task.cancel()


# shutdown 同步 drain：取消 flush 循环后调用，等 CH 确认落盘（失败仅记日志，残余丢弃不崩）
async def drain() -> None:
    global _request_log_ring, _switch_log_buffer
    request_batch = _request_log_ring
    _request_log_ring = []
    switch_batch = _switch_log_buffer
    _switch_log_buffer = []
    if request_batch:
        try:
            await proxy_stats_ch.insert_request_logs(request_batch)
        except Exception as e:
            traceback.print_exc()
            print(f"[proxy_stats_buffer] shutdown 请求日志落盘失败（{len(request_batch)} 条丢失）: {e}")
    if switch_batch:
        try:
            await proxy_stats_ch.insert_switch_logs(switch_batch)
        except Exception as e:
            traceback.print_exc()
            print(f"[proxy_stats_buffer] shutdown 切换日志落盘失败（{len(switch_batch)} 条丢失）: {e}")
