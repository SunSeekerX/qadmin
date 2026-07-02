# 资源趋势服务（Go/Rust 独有域，对齐 server_go monitor_service.go 的 Resource 段 + Rust mon_resource_service）
# table-sizes: 优先读 sys_table_size_snapshot 最新快照，无快照回退 information_schema.TABLES 实时查
# redis-memory: 读 List qadmin:sys:mem_snapshot 最新快照，无快照则现场采样一个当前点
import json

from sqlalchemy import text

from app.infra.redis import redis
from app.libs import utc_now

# Redis 内存快照 List key（与 Nest/Go/Rust 字面量一致）
SYS_MEM_SNAPSHOT_KEY = "qadmin:sys:mem_snapshot"
# List 最多保留条数（对齐 NestJS SysRedisKeyLimits.MEM_SNAPSHOT_MAX，每小时一次约 7 天；多后端共写同一 List 须一致）
MEM_SNAPSHOT_MAX = 168
# Redis 采样上限与 top-N（对齐 Go sampleSize/topN）
_SAMPLE_SIZE = 200
_TOP_N = 30


# ========== 表大小 ==========


# 最新表大小快照（无 sys_table_size_snapshot 数据时回退 information_schema 实时查）
async def get_latest_table_sizes(db) -> list[dict]:
    snapshot_at = await _latest_snapshot_at(db)
    if snapshot_at is not None:
        sql = text(
            "SELECT snapshot_at AS snapshotAt, table_name AS tableName, table_rows AS tableRows, "
            "data_size_mb AS dataSizeMb, index_size_mb AS indexSizeMb "
            "FROM sys_table_size_snapshot "
            "WHERE snapshot_at = :snapshotAt "
            "ORDER BY CAST(data_size_mb AS DECIMAL(12,2)) DESC, table_name ASC"
        )
        rows = (await db.execute(sql, {"snapshotAt": snapshot_at})).mappings().all()
        if rows:
            return [
                {
                    "snapshotAt": row["snapshotAt"],
                    "tableName": row["tableName"],
                    "tableRows": row["tableRows"],
                    "dataSizeMb": row["dataSizeMb"],
                    "indexSizeMb": row["indexSizeMb"],
                }
                for row in rows
            ]

    # 回退：直接查 information_schema 当前各表大小
    sql = text(
        "SELECT TABLE_NAME AS tableName, TABLE_ROWS AS tableRows, "
        "DATA_LENGTH AS dataLength, INDEX_LENGTH AS indexLength "
        "FROM information_schema.TABLES "
        "WHERE TABLE_SCHEMA = DATABASE() "
        "ORDER BY DATA_LENGTH DESC, TABLE_NAME ASC"
    )
    rows = (await db.execute(sql)).mappings().all()
    result = []
    for row in rows:
        data_length = float(row["dataLength"] or 0)
        index_length = float(row["indexLength"] or 0)
        result.append(
            {
                "tableName": row["tableName"],
                "tableRows": str(int(row["tableRows"] or 0)),
                "dataSizeMb": f"{data_length / (1024 * 1024):.2f}",
                "indexSizeMb": f"{index_length / (1024 * 1024):.2f}",
            }
        )
    return result


# 指定表的大小趋势（按 snapshot_at 升序，无快照表/查询失败返回空）
async def get_table_size_trend(db, table_name: str, days: int) -> list[dict]:
    if days < 1:
        days = 7
    if not table_name:
        return []
    from datetime import timedelta

    cutoff = utc_now() - timedelta(days=days)
    sql = text(
        "SELECT snapshot_at AS snapshotAt, table_name AS tableName, table_rows AS tableRows, "
        "data_size_mb AS dataSizeMb, index_size_mb AS indexSizeMb "
        "FROM sys_table_size_snapshot "
        "WHERE table_name = :tableName AND snapshot_at > :cutoff "
        "ORDER BY snapshot_at ASC"
    )
    try:
        rows = (await db.execute(sql, {"tableName": table_name, "cutoff": cutoff})).mappings().all()
    except Exception as e:
        # 快照表不存在或查询失败时返回空（对齐 Go 查询失败兜底）
        import traceback

        traceback.print_exc()
        print(f"[monitor] 查询表大小趋势失败 table={table_name}: {e}")
        return []
    return [
        {
            "snapshotAt": row["snapshotAt"],
            "tableName": row["tableName"],
            "tableRows": row["tableRows"],
            "dataSizeMb": row["dataSizeMb"],
            "indexSizeMb": row["indexSizeMb"],
        }
        for row in rows
    ]


# 取快照表最新 snapshot_at；表不存在则视为无快照
async def _latest_snapshot_at(db):
    sql = text("SELECT MAX(snapshot_at) AS snapshotAt FROM sys_table_size_snapshot")
    try:
        return (await db.execute(sql)).scalar_one_or_none()
    except Exception:
        return None


# ========== Redis 内存 ==========


# 最新 Redis 内存快照（List 头部；为空则现场采样一个当前点）
async def get_latest_redis_memory(db=None) -> dict | None:
    raw = await redis.lindex(SYS_MEM_SNAPSHOT_KEY, 0)
    if raw:
        return json.loads(raw)
    return await _sample_redis_memory_snapshot()


# Redis 内存历史（仅汇总，剥离 topKeys/prefixStats，对齐 Go GetRedisMemoryHistory）
async def get_redis_memory_history(limit: int) -> list[dict]:
    if limit < 1:
        limit = 24
    items = await redis.lrange(SYS_MEM_SNAPSHOT_KEY, 0, limit - 1)
    result = []
    for item in items:
        snapshot = json.loads(item)
        snapshot.pop("topKeys", None)
        snapshot.pop("prefixStats", None)
        result.append(snapshot)
    return result


# 现场采样一个 Redis 内存快照（无历史快照时返回当前点；不写入 List）
async def _sample_redis_memory_snapshot() -> dict:
    info = await redis.info("memory")
    db_size = await redis.dbsize()

    used_memory = int(info.get("used_memory") or 0)
    used_memory_human = info.get("used_memory_human") or "0B"

    # SCAN 采样 + MEMORY USAGE / TYPE / TTL（禁 KEYS）
    key_sizes: list[dict] = []
    prefix_totals: dict[str, dict] = {}
    cursor = 0
    while len(key_sizes) < _SAMPLE_SIZE:
        cursor, keys = await redis.scan(cursor=cursor, match="*", count=100)
        if not keys and cursor == 0:
            break
        remaining = _SAMPLE_SIZE - len(key_sizes)
        if len(keys) > remaining:
            keys = keys[:remaining]
        for key in keys:
            bytes_used = await redis.memory_usage(key) or 0
            key_type = await redis.type(key)
            ttl = await redis.ttl(key)
            key_sizes.append({"key": key, "bytes": bytes_used, "type": key_type, "ttl": ttl})

            parts = key.split(":")
            prefix = f"{parts[0]}:{parts[1]}" if len(parts) >= 2 else parts[0]
            stat = prefix_totals.get(prefix)
            if stat is None:
                stat = {"prefix": prefix, "count": 0, "totalBytes": 0}
                prefix_totals[prefix] = stat
            stat["count"] += 1
            stat["totalBytes"] += bytes_used
        if cursor == 0:
            break

    sampled_keys = len(key_sizes)
    key_sizes.sort(key=lambda item: item["bytes"], reverse=True)
    top_keys = key_sizes[:_TOP_N]

    prefix_stats = sorted(prefix_totals.values(), key=lambda item: item["totalBytes"], reverse=True)
    prefix_stats = prefix_stats[:_TOP_N]

    return {
        "snapshotAt": utc_now().isoformat() + "Z",
        "totalKeys": db_size,
        "usedMemory": used_memory,
        "usedMemoryHuman": used_memory_human,
        "sampledKeys": sampled_keys,
        "topKeys": top_keys,
        "prefixStats": prefix_stats,
    }
