# 定时任务调度器：对齐项目决策 2026-06-14 方案 A（Redis 分布式锁去重，替代 Bull）
# 每分钟遍历 status=0 的 job，cron 命中本分钟则用 Redis SET NX PX 抢锁，抢到才执行
# 多 worker 共用同一 Redis，同 jobId 同分钟只跑一次；执行 invoke_target 并写 job_log
# 调度器用独立 DB 会话（SessionFactory，非请求级 get_db）；start() 由主控在 lifespan 调用
import asyncio
import re
import time
import traceback

from croniter import croniter

from app.core import tenant_context
from app.core.redis_keys import JobLockKeys, JobLockTTL
from app.db.session import SessionFactory
from app.infra.redis import redis
from app.libs import utc_now
from app.modules.monitor.job.job_entities import Job, JobLog
from app.modules.system import tenant_service

# tick 节奏：每 60 秒扫描一次
_TICK_INTERVAL = 60
_RUN_LOCK_MS = 3_600_000
_LANG = "python"


# ========== handler 注册表（invoke_target 名 -> Python 异步函数）==========
# 各后端各自实现同名 handler，未注册的 handler 本端跳过并记 job_log "未实现"
# invoke_target 形如 "JobService.ceshi(1,2,3,true)"，取括号前的名做 key


# 内置 demo handler（移植旧 JobService.ceshi，纯演示无副作用）
async def _demo(*args) -> None:
    print(f"[job] demo 定时任务执行 args={args} {utc_now()}")


_JOB_REGISTRY: dict = {
    "JobService.ceshi": _demo,
    "demo": _demo,
}


# 从 invoke_target 解析 (handler名, 位置参数列表)
# "JobService.ceshi(1,2,3,true)" -> ("JobService.ceshi", [1, 2, 3, True])
def _parse_invoke_target(invoke_target: str) -> tuple[str, list]:
    invoke_target = (invoke_target or "").strip()
    match = re.match(r"^([^(]+)(?:\((.*)\))?$", invoke_target)
    if not match:
        return invoke_target, []
    name = match.group(1).strip()
    raw_args = match.group(2)
    args: list = []
    if raw_args:
        for token in raw_args.split(","):
            token = token.strip()
            if not token:
                continue
            args.append(_coerce_arg(token))
    return name, args


# 单个参数字面量转 Python 值（去引号字符串 / 布尔 / 数字，其余原样字符串）
def _coerce_arg(token: str):
    if (token.startswith("'") and token.endswith("'")) or (token.startswith('"') and token.endswith('"')):
        return token[1:-1]
    lower = token.lower()
    if lower == "true":
        return True
    if lower == "false":
        return False
    try:
        return int(token)
    except ValueError:
        pass
    try:
        return float(token)
    except ValueError:
        pass
    return token


# ========== cron 匹配 ==========

# cron 归一化：RuoYi/Quartz 6-7 段（含秒）去掉秒段取标准 5 段；'?' 当 '*' 处理
def _normalize_cron(expr: str) -> str:
    parts = (expr or "").strip().split()
    five = parts[1:6] if len(parts) >= 6 else parts
    return " ".join("*" if p == "?" else p for p in five)


# 标准 5 段表达式在指定分钟是否到点（按业务时区）
def _is_due_at(expr5: str, minute_bucket: int) -> bool:
    from app.libs import BIZ_TZ
    from datetime import datetime, timezone as _tz
    start_of_minute = minute_bucket * 60
    try:
        utc_dt = datetime.fromtimestamp(start_of_minute + 59, tz=_tz.utc)
        biz_offset = int(utc_dt.astimezone(BIZ_TZ).utcoffset().total_seconds())
        base = (start_of_minute + 59) + biz_offset
        itr = croniter(expr5, base)
        prev_ts = itr.get_prev(float) - biz_offset
        return prev_ts >= start_of_minute
    except Exception as e:
        traceback.print_exc()
        print(f"[job] cron 解析失败 expr={expr5} err={e}")
        return False


# ========== 执行 ==========

async def _run_handler_for_job(db, job: dict) -> tuple[str, str, str]:
    name, args = _parse_invoke_target(job["invokeTarget"])
    handler = _JOB_REGISTRY.get(name)
    if handler is None:
        return "1", "未实现", f"调用目标未注册: {name}"
    try:
        if job.get("tenantScope") == "1" and tenant_context.is_enabled():
            for tenant_id in await tenant_service.get_tenant_id_list(db):
                with tenant_context.with_store(tenant_id):
                    await handler(*args)
        elif (job.get("concurrent") or "1") == "0":
            async def bg() -> None:
                try:
                    await handler(*args)
                except Exception:
                    traceback.print_exc()
            asyncio.create_task(bg())
        else:
            await handler(*args)
        return "0", "执行成功", ""
    except Exception as e:
        traceback.print_exc()
        return "1", "执行失败了", str(e)


# 执行单个任务并写 job_log；返回是否真正执行了（禁止并发下可能因运行锁失败而跳过）
async def run_job(db, job: dict) -> bool:
    lock_key = None
    token = None
    if (job.get("concurrent") or "1") == "1":
        lock_key = JobLockKeys.running(job["jobId"])
        token = str(utc_now().timestamp())
        acquired = await redis.set(lock_key, token, px=_RUN_LOCK_MS, nx=True)
        if not acquired:
            return False
    try:
        status, message, exception_info = await _run_handler_for_job(db, job)
        log = JobLog(
            job_name=job["jobName"],
            job_group=job["jobGroup"],
            invoke_target=job["invokeTarget"],
            job_message=message,
            status=status,
            exception_info=exception_info,
            create_time=utc_now(),
        )
        db.add(log)
        await db.flush()
        return True
    finally:
        if lock_key and token:
            await redis.eval(
                "if redis.call('GET', KEYS[1]) == ARGV[1] then return redis.call('DEL', KEYS[1]) end return 0",
                1,
                lock_key,
                token,
            )


def _due_minute_buckets(expr5: str, current_minute: int, last_tick_minute: int | None, misfire_policy: str) -> list[int]:
    start_minute = current_minute if last_tick_minute is None else max(last_tick_minute + 1, 0)
    missed: list[int] = []
    for bucket in range(start_minute, current_minute):
        if _is_due_at(expr5, bucket):
            missed.append(bucket)
    current_due = _is_due_at(expr5, current_minute)
    if misfire_policy == "1":
        return list(dict.fromkeys(missed + ([current_minute] if current_due else [])))
    if misfire_policy == "2":
        return [missed[-1]] if missed else ([current_minute] if current_due else [])
    return [current_minute] if current_due else []


# 一次 tick：扫描 status=0 任务，cron 到点的抢分布式锁，抢到则执行
async def _tick() -> None:
    unix_minute = int(time.time() // 60)
    async with SessionFactory() as session:
        rows = (await session.execute(Job.__table__.select().where(Job.status == "0"))).all()
        for row in rows:
            mapping = row._mapping
            expr5 = _normalize_cron(mapping["cron_expression"])
            last_tick_raw = await redis.get(JobLockKeys.last_tick(_LANG, mapping["job_id"]))
            last_tick_minute = int(last_tick_raw) if last_tick_raw and last_tick_raw.isdigit() else None
            due_buckets = _due_minute_buckets(expr5, unix_minute, last_tick_minute, mapping.get("misfire_policy") or "3")
            if not due_buckets:
                continue
            job = {
                "jobId": mapping["job_id"],
                "jobName": mapping["job_name"],
                "jobGroup": mapping["job_group"],
                "invokeTarget": mapping["invoke_target"],
                "concurrent": mapping.get("concurrent") or "1",
                "tenantScope": mapping.get("tenant_scope") or "0",
            }
            for bucket in due_buckets:
                # 锁 key = qadmin:lock:cron:{jobId}:{unixMinute}，SET NX PX，不释放靠 TTL 过期
                lock_key = JobLockKeys.cron(mapping["job_id"], bucket)
                acquired = await redis.set(lock_key, "1", px=JobLockTTL.CRON_MS, nx=True)
                if not acquired:
                    continue
                await run_job(session, job)
            await redis.set(JobLockKeys.last_tick(_LANG, mapping["job_id"]), str(unix_minute))
        await session.commit()


_task: asyncio.Task | None = None


# 后台循环：每分钟一次 tick（FastAPI lifespan 调用 start）
async def _loop() -> None:
    while True:
        await asyncio.sleep(_TICK_INTERVAL)
        try:
            await _tick()
        except Exception as e:
            traceback.print_exc()
            print(f"[job] 调度 tick 异常: {e}")


# 启动调度器后台任务（主控在 lifespan 调用）
async def start() -> None:
    global _task
    _task = asyncio.create_task(_loop())
    print("[job] 调度器启动")


# 优雅停止
async def stop() -> None:
    if _task:
        _task.cancel()
    print("[job] 调度器停止")
