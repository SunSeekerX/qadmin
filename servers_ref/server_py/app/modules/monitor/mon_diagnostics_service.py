# 系统底座级性能诊断（对齐 NestJS MonDiagnosticsService）：CPU 采样 / 实时实测指标 / AI 诊断报告 / 诊断 Key
# CPU 采样用 Python 标准库 cProfile（确定性 profiler，无第三方依赖），聚合函数级自身耗时(tottime) top N + 源码位置
# realtime/进程指标复用 mon_server_service 的 /proc 读取（不引入 psutil），与本端既有采集口径一致
# diag-key 存 sys_config(configKey=mon_diag_api_key)，公开通道开关走 env mon_diag_public_enabled
import asyncio
import cProfile
import os
import pstats
import secrets
import time
import traceback

from sqlalchemy import select
from sqlalchemy.ext.asyncio import AsyncSession

from app.core.config import settings
from app.core.response import ApiException
from app.infra.redis import redis
from app.infra.worker import WORKER_ID
from app.libs import utc_now
from app.modules.monitor import mon_server_service
from app.modules.system.config_entities import SysConfig

# diag-key 的 sys_config 键名（跨后端契约逐字一致）
_DIAG_KEY_CONFIG = "mon_diag_api_key"

# 同一时刻只允许一个 CPU 采样（cProfile 全局 setprofile，多个并发会互相覆盖）
_cpu_profile_running = False


# ========== CPU Profile（按需采样，cProfile 确定性分析）==========


# 读本进程累计 CPU ticks（utime+stime，/proc/self/stat 第 14/15 字段）
def _read_self_cpu_ticks() -> float:
    try:
        with open("/proc/self/stat") as f:
            fields = f.read().split()
        return float(fields[13]) + float(fields[14])
    except (OSError, ValueError, IndexError):
        return 0.0


# 采 seconds 秒：enable→await sleep→disable，期间事件循环上运行的协程调用都被记录（单线程事件循环语义）
# 聚合每函数自身耗时(tottime) 占比 top N + 源码位置，结构对齐 NestJS runCpuProfile
async def run_cpu_profile(seconds: int, top: int, include_raw: bool) -> dict:
    global _cpu_profile_running
    if _cpu_profile_running:
        raise ApiException("已有 CPU 采样进行中，请稍后再试")
    _cpu_profile_running = True
    profiler = cProfile.Profile()
    try:
        t0 = time.perf_counter()
        profiler.enable()
        await asyncio.sleep(seconds)
        profiler.disable()
        total_ms = round((time.perf_counter() - t0) * 1000)

        stats = pstats.Stats(profiler)
        # stats.stats: {(file, line, func): (cc, nc, tt, ct, callers)}；tt=自身耗时(秒) ct=累计耗时(秒)
        entries = []
        total_calls = 0
        sum_tt = 0.0
        for (file_name, line_no, func_name), (_cc, nc, tt, _ct, _callers) in stats.stats.items():
            total_calls += nc
            sum_tt += tt
            loc = f"{file_name}:{line_no}" if file_name and file_name != "~" else ""
            entries.append({"tt": tt, "fn": func_name, "loc": loc})

        denom = sum_tt or 1.0

        def round1(v: float) -> float:
            return round(v * 10) / 10

        entries.sort(key=lambda e: e["tt"], reverse=True)
        hot = [
            {
                "pct": round1(e["tt"] / denom * 100),
                "ms": round(e["tt"] * 1000),
                "fn": e["fn"],
                "loc": e["loc"],
            }
            for e in entries[:top]
        ]
        result = {
            "workerId": WORKER_ID,
            "lang": "python",
            "pid": os.getpid(),
            "seconds": seconds,
            # cProfile 为确定性 profiler 无采样 tick，totalSamples 记录窗口内总调用次数（口径与展示 pct 分母不同，见 note）
            "totalSamples": total_calls,
            "totalMs": total_ms,
            "hot": hot,
            "note": "pct=函数自身耗时(tottime)占比(不含子调用)；cProfile 为确定性分析(非采样)，totalSamples 为窗口内总调用数；多 worker 部署下本结果仅代表 workerId 这一个进程",
        }
        if include_raw:
            # 原始：全部函数的自身/累计耗时（毫秒），供离线对照
            result["raw"] = [
                {
                    "fn": func_name,
                    "loc": f"{file_name}:{line_no}",
                    "calls": nc,
                    "ttMs": round(tt * 1000),
                    "ctMs": round(ct * 1000),
                }
                for (file_name, line_no, func_name), (_cc, nc, tt, ct, _callers) in stats.stats.items()
            ]
        return result
    finally:
        _cpu_profile_running = False


# ========== 实时运行指标（1 秒窗口实测）==========


# cpuPercent 用 /proc/self/stat ticks 差分实测；eventLoopLagMs 用 sleep 超时实测（asyncio 无原生 ELU，用延迟近似）
async def get_realtime_stats() -> dict:
    ticks0 = _read_self_cpu_ticks()
    t0 = time.monotonic()
    await asyncio.sleep(1.0)
    elapsed = time.monotonic() - t0
    ticks1 = _read_self_cpu_ticks()

    try:
        clk = float(os.sysconf("SC_CLK_TCK"))
    except (ValueError, OSError):
        clk = 100.0
    cpu_percent = (ticks1 - ticks0) / clk / elapsed * 100.0 if elapsed > 0 and clk > 0 else 0.0
    # 事件循环延迟：实际睡眠超出预期 1s 的毫秒数，越大说明主线程被同步代码占满（类比 ELU 高）
    loop_lag_ms = max(0.0, (elapsed - 1.0) * 1000.0)

    rss = mon_server_service._read_self_rss()
    return {
        "workerId": WORKER_ID,
        "lang": "python",
        "pid": os.getpid(),
        "uptimeSec": mon_server_service.get_process_info()["uptime"],
        # 进程真实 CPU 占用（单核 100% 为满）
        "cpuPercent": round(cpu_percent * 10) / 10,
        # asyncio 无原生 ELU，用事件循环延迟(ms)近似主线程忙碌程度
        "eventLoopLagMs": round(loop_lag_ms * 10) / 10,
        "memory": {"rss": rss, "heapUsed": rss, "heapTotal": rss, "external": 0},
    }


# ========== Redis 慢日志 ==========


async def get_redis_slow_log(count: int) -> list[dict]:
    try:
        raw = await redis.execute_command("SLOWLOG", "GET", count)
        result = []
        for entry in raw or []:
            command = entry[3]
            result.append({
                "id": entry[0],
                "timestamp": entry[1],
                "durationUs": entry[2],
                "command": " ".join(str(c) for c in command) if isinstance(command, (list, tuple)) else str(command),
            })
        return result
    except Exception as e:
        traceback.print_exc()
        print(f"[diagnostics] Redis SLOWLOG 获取失败: {e}")
        return []


# ========== AI 诊断报告（一次拿全）==========


async def get_ai_report() -> dict:
    realtime = await get_realtime_stats()
    metrics = mon_server_service.get_process_info()
    return {
        "generatedAt": utc_now().strftime("%Y-%m-%dT%H:%M:%S.") + f"{utc_now().microsecond // 1000:03d}Z",
        "realtime": realtime,
        "metrics": metrics,
        # server_py 无慢 SQL 收集器（NestJS 专属），槽位置空保持结构对齐
        "slowQueries": [],
        "redisSlowLog": await get_redis_slow_log(20),
        "hint": "cpuPercent/eventLoopLagMs 异常时，用 cpu-profile?seconds=10 采样定位函数级热点",
    }


# ========== AI 诊断 Key（存 sys_config）==========


async def get_diag_key(db: AsyncSession) -> str | None:
    row = (await db.execute(select(SysConfig).where(SysConfig.config_key == _DIAG_KEY_CONFIG))).scalar_one_or_none()
    return row.config_value if row and row.config_value else None


async def regenerate_diag_key(db: AsyncSession) -> str:
    key = "diag_" + secrets.token_hex(24)
    now = utc_now()
    row = (await db.execute(select(SysConfig).where(SysConfig.config_key == _DIAG_KEY_CONFIG))).scalar_one_or_none()
    if row:
        row.config_value = key
        row.update_time = now
    else:
        db.add(SysConfig(
            config_name="AI 诊断接口访问 Key",
            config_key=_DIAG_KEY_CONFIG,
            config_value=key,
            config_type="N",
            remark="持有者可免登录访问 /monitor/diag/*",
            create_by="",
            update_by="",
            create_time=now,
            update_time=now,
        ))
    await db.flush()
    print(f"[diagnostics] AI 诊断 Key 已{'重置' if row else '生成'}")
    return key


# 公开通道鉴权：env 关闭→404(对外不暴露端点存在)；key 缺失/不符→401
async def assert_diag_key(db: AsyncSession, key: str | None) -> None:
    if not settings.mon_diag_public_enabled:
        raise ApiException("Not Found", 404)
    expected = await get_diag_key(db)
    if not expected or not key or key != expected:
        raise ApiException("诊断 Key 无效或未配置", 401)
