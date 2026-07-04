# 进程监控服务（Go/Rust 独有域，对齐 server_go monitor_service.go / server_rust mon_worker_service.rs）
# 读侧严格匹配 app/infra/worker.py 的写侧 key 结构：
#   Hash qadmin:workers  field=workerId value=JSON{lang,pid,hostname,startedAt}
#   qadmin:worker:{id}:heartbeat            在线判定（存在即在线，PX 30s 过期）
#   qadmin:worker:{id}:snapshot:process     进程指标快照 JSON camelCase
#   qadmin:worker:{id}:snapshot:trends      趋势快照 JSON {memory,eventLoop,mysqlPool}
#   qadmin:worker:{id}:snapshot:slots       并发槽快照 JSON（Python 端不写，远端 worker 可能有）
# 本进程自身也注册在 qadmin:workers 且向 Redis 写快照，故统一从 Redis 聚合即天然含自身
import json

from app.core.redis_keys import WORKERS_KEY, worker_heartbeat_key, worker_snapshot_key
from app.infra.redis import redis
from app.infra.worker import WORKER_ID
from app.log import get_logger

logger = get_logger("worker")


# 获取所有在线 worker（HGETALL workers，按心跳存活过滤，惰性清理无心跳的僵尸 + 其快照）
async def _get_online_workers() -> list[dict]:
    all_workers = await redis.hgetall(WORKERS_KEY)
    result: list[dict] = []
    for worker_id, info_json in all_workers.items():
        # 心跳 key 存在判定在线，缺失即僵尸
        if not await redis.exists(worker_heartbeat_key(worker_id)):
            await redis.hdel(WORKERS_KEY, worker_id)
            for snapshot_type in ("trends", "process", "slots"):
                await redis.delete(worker_snapshot_key(worker_id, snapshot_type))
            continue
        try:
            info = json.loads(info_json)
        except Exception:
            logger.exception("解析 worker 注册信息失败")
            continue
        result.append(
            {
                "id": worker_id,
                "lang": info.get("lang") or "unknown",
                "pid": info.get("pid") or 0,
                "hostname": info.get("hostname") or "unknown",
                "startedAt": info.get("startedAt") or "",
            }
        )
    return result


# GET /monitor/worker/list —— 在线 worker 列表 [{id,lang,pid,hostname,startedAt}]
async def get_worker_list() -> list[dict]:
    return await _get_online_workers()


# GET /monitor/worker/metrics —— 聚合所有在线 worker 指标 {workers,metrics,slots}
# 每个在线 worker 读 :snapshot:process（指标）与 :snapshot:slots（并发槽，归一为 totalConcurrent/totalWaiting）
async def get_all_worker_metrics() -> dict:
    worker_list = await _get_online_workers()
    metrics: dict = {}
    slots: dict = {}
    workers: list[dict] = []

    for worker in worker_list:
        worker_id = worker["id"]
        process_raw = await redis.get(worker_snapshot_key(worker_id, "process"))
        slots_raw = await redis.get(worker_snapshot_key(worker_id, "slots"))

        has_metrics = False
        if process_raw:
            try:
                metrics[worker_id] = json.loads(process_raw)
                has_metrics = True
            except Exception:
                logger.exception("解析 worker 进程快照失败")

        has_slots = False
        if slots_raw:
            try:
                slot_data = json.loads(slots_raw)
            except Exception:
                logger.exception("解析 worker 并发槽快照失败")
                slot_data = None
            if slot_data is not None:
                has_slots = True
                # 兼容两种格式：直接存 {totalConcurrent,totalWaiting}；或 NestJS 版 {slots:[{c}],waiting:[{w}]}
                if "totalConcurrent" in slot_data:
                    slots[worker_id] = slot_data
                else:
                    total_concurrent = 0
                    for slot in slot_data.get("slots") or []:
                        total_concurrent += int(slot.get("c") or 0)
                    total_waiting = 0
                    for wait in slot_data.get("waiting") or []:
                        total_waiting += int(wait.get("w") or 0)
                    slots[worker_id] = {"totalConcurrent": total_concurrent, "totalWaiting": total_waiting}
        if not has_slots:
            slots[worker_id] = {"totalConcurrent": 0, "totalWaiting": 0}

        workers.append(
            {
                "id": worker_id,
                "lang": worker["lang"],
                "pid": worker["pid"],
                "hostname": worker["hostname"],
                "startedAt": worker["startedAt"],
                "hasMetrics": has_metrics,
                "hasSlots": has_slots,
            }
        )

    return {"workers": workers, "metrics": metrics, "slots": slots}


# 读指定 worker 的趋势快照 :snapshot:trends（JSON {memory,eventLoop,mysqlPool}），无则 None
async def _read_trends(worker_id: str) -> dict | None:
    raw = await redis.get(worker_snapshot_key(worker_id, "trends"))
    if not raw:
        return None
    try:
        return json.loads(raw)
    except Exception:
        logger.exception("解析 worker 趋势快照失败")
        return None


# GET /monitor/worker/trends —— 趋势数据，按 workerId 查询参数路由（对齐 Go GetWorkerTrends 语义）
# 空 / 自身 ID / 指定单个 ID -> 返回单个 {memory,eventLoop,mysqlPool} 对象
# "all" -> 返回 {workerId: trends} 映射（全部在线 worker）
async def get_worker_trends(worker_id: str) -> dict:
    empty_trends = {"memory": [], "eventLoop": [], "mysqlPool": []}

    if not worker_id or worker_id == WORKER_ID:
        # 自身趋势：Python 端自身也写 Redis，直接读自身快照
        return await _read_trends(WORKER_ID) or empty_trends

    if worker_id == "all":
        result: dict = {}
        for worker in await _get_online_workers():
            trends = await _read_trends(worker["id"])
            if trends is not None:
                result[worker["id"]] = trends
        return result

    # 指定单个 worker：返回其趋势对象（无快照则空壳）
    return await _read_trends(worker_id) or empty_trends
