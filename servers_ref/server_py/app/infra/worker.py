# Worker 注册与指标上报：对齐 Rust mon_worker_service / Go monitor_service
# 进程注册进 Redis qadmin:workers，写心跳与指标快照，监控页统一聚合展示各语言 worker
# 这是"Python 作为 worker 与 Nest/Go/Rust 共存"的核心
import asyncio
import json
import os
import socket
import time
from collections import deque

from app.core.redis_keys import (
    WORKERS_KEY,
    WORKER_HEARTBEAT_TTL_MS,
    WORKER_SNAPSHOT_TTL_SEC,
    worker_heartbeat_key,
    worker_snapshot_key,
)
from app.db.session import engine
from app.infra.redis import redis
from app.libs import utc_now

# 心跳/采样节奏（对齐 Rust 常量）
_HEARTBEAT_INTERVAL = 10
_ZOMBIE_INTERVAL = 120
_SAMPLE_INTERVAL = 10
_SNAPSHOT_EVERY = 3  # 每 3 次采样(30s)写一次快照
_MAX_SAMPLES = 180  # 30 分钟 x 每 10 秒

# worker 标识：HOSTNAME 优先，回退 COMPUTERNAME / socket
_HOSTNAME = os.environ.get("HOSTNAME") or os.environ.get("COMPUTERNAME") or socket.gethostname()
_PID = os.getpid()
WORKER_ID = f"python_{_HOSTNAME}_{_PID}"

_START_TS = time.time()
_started_at_iso = utc_now().isoformat() + "Z"

# 趋势历史（进程内）
_memory_history: deque = deque(maxlen=_MAX_SAMPLES)
_event_loop_history: deque = deque(maxlen=_MAX_SAMPLES)
_mysql_pool_history: deque = deque(maxlen=_MAX_SAMPLES)
_sample_count = 0
_cpu_prev: tuple[float, float] | None = None  # (ticks, monotonic)
_loop_lag_ms = 0.0


# ---------- /proc 读取（Linux/WSL；非 Linux 回退 0）----------
def _read_rss_bytes() -> int:
    try:
        with open("/proc/self/status") as f:
            for line in f:
                if line.startswith("VmRSS:"):
                    return int(line.split()[1]) * 1024
    except OSError:
        pass
    return 0


def _read_vm_size_bytes() -> int:
    try:
        with open("/proc/self/status") as f:
            for line in f:
                if line.startswith("VmSize:"):
                    return int(line.split()[1]) * 1024
    except OSError:
        pass
    return 0


def _read_fd_count() -> int:
    try:
        return len(os.listdir("/proc/self/fd"))
    except OSError:
        return 0


# CPU 百分比：对齐 Rust 口径（不除以核数）
def _read_cpu_percent() -> float:
    global _cpu_prev
    try:
        with open("/proc/self/stat") as f:
            fields = f.read().split()
        ticks = float(fields[13]) + float(fields[14])
        clk = float(os.sysconf("SC_CLK_TCK"))
    except (OSError, ValueError, IndexError):
        return 0.0
    now = time.monotonic()
    percent = 0.0
    if _cpu_prev is not None:
        prev_ticks, prev_time = _cpu_prev
        elapsed = now - prev_time
        if elapsed > 0:
            percent = max(0.0, ticks - prev_ticks) / clk / elapsed * 100.0
    _cpu_prev = (ticks, now)
    return percent


def _mysql_pool_stats() -> tuple[int, int, int]:
    # (total, free, limit)；AsyncEngine 的连接池在 sync_engine.pool 上
    try:
        pool = engine.sync_engine.pool
        total = pool.size() + pool.overflow()
        free = pool.checkedin()
        limit = pool.size() + pool._max_overflow
        return total, free, limit
    except Exception:
        return 0, 0, 0


# ---------- 注册/注销/心跳 ----------
async def register() -> None:
    info = {"lang": "python", "pid": _PID, "hostname": _HOSTNAME, "startedAt": _started_at_iso}
    await redis.hset(WORKERS_KEY, WORKER_ID, json.dumps(info))
    await redis.set(worker_heartbeat_key(WORKER_ID), "1", px=WORKER_HEARTBEAT_TTL_MS)


async def deregister() -> None:
    await redis.hdel(WORKERS_KEY, WORKER_ID)
    await redis.delete(worker_heartbeat_key(WORKER_ID))
    for t in ("trends", "process", "slots", "runtime"):
        await redis.delete(worker_snapshot_key(WORKER_ID, t))


async def _heartbeat() -> None:
    await redis.set(worker_heartbeat_key(WORKER_ID), "1", px=WORKER_HEARTBEAT_TTL_MS)
    info = {
        "lang": "python",
        "pid": _PID,
        "hostname": _HOSTNAME,
        "startedAt": _started_at_iso,
        "lastHeartbeat": utc_now().strftime("%Y-%m-%dT%H:%M:%SZ"),
    }
    await redis.hset(WORKERS_KEY, WORKER_ID, json.dumps(info))


async def _cleanup_zombies() -> None:
    all_workers = await redis.hgetall(WORKERS_KEY)
    for wid in all_workers:
        if wid == WORKER_ID:
            continue
        if not await redis.exists(worker_heartbeat_key(wid)):
            await redis.hdel(WORKERS_KEY, wid)
            for t in ("trends", "process", "slots"):
                await redis.delete(worker_snapshot_key(wid, t))


# ---------- 采样与快照 ----------
async def _sample() -> None:
    global _sample_count
    now_ms = int(utc_now().timestamp() * 1000)
    rss = _read_rss_bytes()
    _memory_history.append({"timestamp": now_ms, "rss": rss})

    el = {"timestamp": now_ms, "mean": _loop_lag_ms, "p50": _loop_lag_ms, "p99": _loop_lag_ms, "max": _loop_lag_ms}
    _event_loop_history.append(el)

    total, free, limit = _mysql_pool_stats()
    pools = {"default": {"total": total, "free": free, "queued": 0, "limit": limit}}
    _mysql_pool_history.append({"timestamp": now_ms, "total": total, "free": free, "pools": pools})

    _sample_count += 1
    if _sample_count % _SNAPSHOT_EVERY == 0:
        await _write_snapshots(rss, total, free, limit, el)


async def _write_snapshots(rss: int, mysql_total: int, mysql_free: int, mysql_limit: int, el: dict) -> None:
    trends = {
        "memory": list(_memory_history),
        "eventLoop": list(_event_loop_history),
        "mysqlPool": list(_mysql_pool_history),
    }
    await redis.set(
        worker_snapshot_key(WORKER_ID, "trends"), json.dumps(trends), ex=WORKER_SNAPSHOT_TTL_SEC
    )

    vm = _read_vm_size_bytes()
    process = {
        "memory": {
            "rss": rss, "heapUsed": rss, "heapTotal": vm, "heapSizeLimit": vm, "external": 0, "arrayBuffers": 0,
        },
        "cpu": {"percent": _read_cpu_percent()},
        "uptime": int(time.time() - _START_TS),
        "handles": _read_fd_count(),
        "eventLoop": {k: el[k] for k in ("mean", "p50", "p99", "max")},
        "mysql": {"total": mysql_total, "free": mysql_free},
        "mysqlPools": {"default": {"total": mysql_total, "free": mysql_free, "queued": 0, "limit": mysql_limit}},
        "mysqlServer": {},
        "redis": {},
        "gc": {"majorCount": 0, "minorCount": 0, "lastPauseMs": 0.0, "maxPauseMs": 0.0, "totalPauseMs": 0.0},
    }
    await redis.set(
        worker_snapshot_key(WORKER_ID, "process"), json.dumps(process), ex=WORKER_SNAPSHOT_TTL_SEC
    )


# ---------- 后台循环 ----------
async def _loop(interval: int, fn) -> None:
    global _loop_lag_ms
    while True:
        start = time.monotonic()
        await asyncio.sleep(interval)
        # 事件循环延迟 = 实际睡眠超出预期的毫秒数
        _loop_lag_ms = max(0.0, (time.monotonic() - start - interval) * 1000.0)
        try:
            await fn()
        except Exception as e:
            import traceback

            traceback.print_exc()
            print(f"[worker] 后台任务异常: {e}")


_tasks: list[asyncio.Task] = []


# 启动注册 + 后台循环（FastAPI lifespan 调用）
async def start() -> None:
    await register()
    await _cleanup_zombies()
    _tasks.append(asyncio.create_task(_loop(_HEARTBEAT_INTERVAL, _heartbeat)))
    _tasks.append(asyncio.create_task(_loop(_ZOMBIE_INTERVAL, _cleanup_zombies)))
    _tasks.append(asyncio.create_task(_loop(_SAMPLE_INTERVAL, _sample)))
    print(f"[worker] 注册完成: {WORKER_ID}")


# 优雅关闭：取消后台任务 + 注销
async def stop() -> None:
    for t in _tasks:
        t.cancel()
    await deregister()
    print(f"[worker] 注销完成: {WORKER_ID}")
