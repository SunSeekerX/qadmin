# 服务监控 + 仪表盘服务（server 对齐 NestJS server.service，dashboard 对齐 server_go monitor_service）
# 采集只读 /proc + os + shutil.disk_usage（不引入新依赖）；MySQL/Redis 状态走只读查询
# cluster 段读 worker.py 写的快照 key，聚合所有在线 worker（含本进程）
import asyncio
import json
import os
import platform
import shutil
import socket
import time

from sqlalchemy import text
from sqlalchemy.ext.asyncio import AsyncSession

from app.core.redis_keys import (
    WORKERS_KEY,
    worker_heartbeat_key,
    worker_snapshot_key,
)
from app.infra import worker
from app.infra.redis import redis
from app.log import get_logger

logger = get_logger("monitor")

# 进程启动时间（uptime 计算）
_PROCESS_START_TS = time.time()

# 真实文件系统类型（对齐 Go realFsTypes，排除 tmpfs/proc/sysfs 等伪文件系统）
_REAL_FS_TYPES = {
    "ext4", "ext3", "ext2", "xfs", "btrfs", "ntfs", "vfat", "fat32",
    "apfs", "hfs", "hfsplus", "zfs", "ufs", "jfs", "reiserfs", "f2fs", "exfat", "9p",
}


# ========== /proc 采集（Linux/WSL；缺文件回退 0）==========


# 字节转 GB 字符串（保留 2 位，对齐 NestJS toFixed(2)）
def _to_gb(num_bytes: float) -> str:
    return f"{num_bytes / (1024 * 1024 * 1024):.2f}"


# 两次读 /proc/stat 算 CPU 使用率：返回 (user, sys, idle) 百分比（对齐 Go readCpuUsagePercent，含 200ms 间隔）
def _read_cpu_stat() -> tuple[int, int, int, int]:
    try:
        with open("/proc/stat") as f:
            line = f.readline()
    except OSError:
        return 0, 0, 0, 1
    fields = line.split()
    if len(fields) < 5 or fields[0] != "cpu":
        return 0, 0, 0, 1
    vals = [int(v) for v in fields[1:]]
    total = sum(vals)
    user = vals[0] + vals[1]
    sys = vals[2]
    idle = vals[3]
    if len(vals) > 4:
        idle += vals[4]
    return user, sys, idle, total


async def _read_cpu_usage_percent() -> tuple[float, float, float]:
    u1, s1, i1, t1 = _read_cpu_stat()
    await asyncio.sleep(0.2)
    u2, s2, i2, t2 = _read_cpu_stat()
    dt = float(t2 - t1)
    if dt == 0:
        return 0.0, 0.0, 100.0
    return (u2 - u1) / dt * 100, (s2 - s1) / dt * 100, (i2 - i1) / dt * 100


# CPU 型号（/proc/cpuinfo model name，缺失返回 Unknown）
def _read_cpu_brand() -> str:
    try:
        with open("/proc/cpuinfo") as f:
            for line in f:
                if line.startswith("model name"):
                    parts = line.split(":", 1)
                    if len(parts) == 2:
                        return parts[1].strip()
    except OSError:
        pass
    return "Unknown"


# 系统内存（/proc/meminfo，单位 kB → bytes）：返回 (total, free, available)
def _read_proc_meminfo() -> tuple[int, int, int]:
    total = free = available = 0
    try:
        with open("/proc/meminfo") as f:
            for line in f:
                fields = line.split()
                if len(fields) < 2:
                    continue
                val = int(fields[1]) * 1024
                if fields[0] == "MemTotal:":
                    total = val
                elif fields[0] == "MemFree:":
                    free = val
                elif fields[0] == "MemAvailable:":
                    available = val
    except OSError:
        pass
    return total, free, available


# 系统负载（/proc/loadavg 前三列，缺失回退 0）
def _read_load_avg() -> list[float]:
    try:
        with open("/proc/loadavg") as f:
            fields = f.read().split()
    except OSError:
        return [0.0, 0.0, 0.0]
    if len(fields) < 3:
        return [0.0, 0.0, 0.0]
    result = []
    for i in range(3):
        try:
            result.append(float(fields[i]))
        except ValueError:
            result.append(0.0)
    return result


# 本机 IP（跳过 loopback / link-local，对齐 Go getLocalIP）
def _get_local_ip() -> str:
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            # 不会真发包，仅用于让内核选出对外网卡 IP
            s.connect(("8.8.8.8", 80))
            ip = s.getsockname()[0]
        finally:
            s.close()
        if ip and not ip.startswith("127.") and not ip.startswith("169.254."):
            return ip
    except OSError:
        pass
    try:
        return socket.gethostbyname(socket.gethostname())
    except OSError:
        return "127.0.0.1"


# /proc/mounts 八进制转义还原（空格=\040 制表=\011 换行=\012 反斜杠=\134），对齐 Go unescapeMountField
def _unescape_mount_field(value: str) -> str:
    if "\\" not in value:
        return value
    out = []
    i = 0
    while i < len(value):
        if value[i] == "\\" and i + 3 < len(value):
            c0, c1, c2 = value[i + 1], value[i + 2], value[i + 3]
            if c0 in "01234567" and c1 in "01234567" and c2 in "01234567":
                out.append(chr((int(c0) << 6) | (int(c1) << 3) | int(c2)))
                i += 4
                continue
        out.append(value[i])
        i += 1
    return "".join(out)


# 挂载点深度（段数，用于每盘取最贴近根的挂载点）
def _mount_depth(path: str) -> int:
    return sum(1 for seg in path.split("/") if seg)


# 磁盘信息：扫 /proc/mounts 过滤真实文件系统，按设备聚合取最浅挂载点，shutil.disk_usage 取容量
def _get_disk_info() -> list[dict]:
    best: dict[str, dict] = {}
    try:
        with open("/proc/mounts") as f:
            lines = f.readlines()
    except OSError:
        lines = []

    for line in lines:
        fields = line.split()
        if len(fields) < 3:
            continue
        device = _unescape_mount_field(fields[0])
        mount_point = _unescape_mount_field(fields[1])
        fs_type = fields[2]
        if fs_type.lower() not in _REAL_FS_TYPES:
            continue
        # 单文件 bind mount（挂载点是文件而非目录）不是真实磁盘，排除
        if not os.path.isdir(mount_point):
            continue
        prev = best.get(device)
        if prev is None or _prefer_mount(mount_point, prev["mountPoint"]):
            best[device] = {"mountPoint": mount_point, "fsType": fs_type}

    disks: list[dict] = []
    for device in sorted(best.keys()):
        m = best[device]
        try:
            usage = shutil.disk_usage(m["mountPoint"])
        except OSError:
            continue
        total_bytes = usage.total
        free_bytes = usage.free
        used_bytes = total_bytes - free_bytes
        use_pct = (used_bytes / total_bytes * 100) if total_bytes > 0 else 0.0
        disks.append({
            "dirName": device,
            "sysTypeName": m["fsType"],
            "typeName": m["mountPoint"],
            "total": _to_gb(total_bytes),
            "free": _to_gb(free_bytes),
            "used": _to_gb(used_bytes),
            "usage": f"{use_pct:.2f}",
        })

    # 兜底：无任何真实盘时取根分区（对齐 Go fallback）
    if not disks:
        try:
            usage = shutil.disk_usage("/")
            total_bytes = usage.total
            free_bytes = usage.free
            used_bytes = total_bytes - free_bytes
            use_pct = (used_bytes / total_bytes * 100) if total_bytes > 0 else 0.0
            disks.append({
                "dirName": "/",
                "sysTypeName": "rootfs",
                "typeName": "/",
                "total": _to_gb(total_bytes),
                "free": _to_gb(free_bytes),
                "used": _to_gb(used_bytes),
                "usage": f"{use_pct:.2f}",
            })
        except OSError:
            pass
    return disks


# 比较两个挂载点：段数少者优先，相同按字典序（对齐 Go preferMount）
def _prefer_mount(a: str, b: str) -> bool:
    depth_a, depth_b = _mount_depth(a), _mount_depth(b)
    if depth_a != depth_b:
        return depth_a < depth_b
    return a < b


# ========== Server Info 分项 ==========


# CPU 信息（含 cpuNum/used/sys/free，对齐 NestJS getCpu；额外补 brand/physicalCores 对齐 Go）
async def get_cpu() -> dict:
    used, sys, idle = await _read_cpu_usage_percent()
    cpu_num = os.cpu_count() or 0
    return {
        "brand": _read_cpu_brand(),
        "cpuNum": cpu_num,
        "physicalCores": cpu_num,
        "used": f"{used:.2f}",
        "sys": f"{sys:.2f}",
        "free": f"{idle:.2f}",
    }


# 内存信息（系统级，total/used/free/usage GB，对齐 NestJS getMem 字段；口径取 /proc/meminfo）
def get_mem() -> dict:
    total, free, available = _read_proc_meminfo()
    used = total - available
    usage = (used / total * 100) if total > 0 else 0.0
    return {
        "total": _to_gb(total),
        "used": _to_gb(used),
        "free": _to_gb(free),
        "usage": f"{usage:.2f}",
    }


# 系统信息（computerName/osName/computerIp/osArch，对齐 NestJS getSys）
def get_sys() -> dict:
    return {
        "computerName": socket.gethostname(),
        "osName": platform.system().lower(),
        "computerIp": _get_local_ip(),
        "osArch": platform.machine(),
    }


# 磁盘列表（对齐 NestJS getSysFiles）
def get_sys_files() -> list[dict]:
    return _get_disk_info()


# 运行时信息（python 版 node 段，对齐 Go getGoRuntime）
def get_runtime() -> dict:
    uptime_secs = int(time.time() - _PROCESS_START_TS)
    days = uptime_secs // 86400
    hours = (uptime_secs % 86400) // 3600
    minutes = (uptime_secs % 3600) // 60
    return {
        "version": platform.python_version(),
        "uptime": f"{days}天{hours}小时{minutes}分钟",
        "cwd": os.getcwd(),
        "numGoroutine": 0,
        "loadAvg": _read_load_avg(),
    }


# 服务监控聚合（cpu/mem/sys/sysFiles + node），cpu 采集含 200ms 间隔故并发
async def get_server_info() -> dict:
    cpu = await get_cpu()
    return {
        "cpu": cpu,
        "mem": get_mem(),
        "sys": get_sys(),
        "sysFiles": get_sys_files(),
        "node": get_runtime(),
    }


# ========== MySQL 状态（dashboard 用，只读查询）==========


async def get_mysql_status(db: AsyncSession) -> dict:
    result = {
        "version": "",
        "uptime": "",
        "uptimeSeconds": 0,
        "connections": 0,
        "maxConnections": 0,
        "threadsRunning": 0,
        "queries": 0,
        "slowQueries": 0,
        "tableCount": 0,
    }

    try:
        row = (await db.execute(text("SELECT VERSION() AS version"))).first()
        if row:
            result["version"] = row[0]
    except Exception:
        logger.exception("查询 MySQL 版本失败")

    try:
        status_rows = (await db.execute(text(
            "SHOW GLOBAL STATUS WHERE Variable_name IN "
            "('Uptime','Threads_connected','Threads_running','Questions','Slow_queries')"
        ))).all()
        for name, value in status_rows:
            val = int(value) if str(value).isdigit() else 0
            if name == "Uptime":
                result["uptimeSeconds"] = val
                d = val // 86400
                h = (val % 86400) // 3600
                m = (val % 3600) // 60
                result["uptime"] = f"{d}天{h}小时{m}分钟"
            elif name == "Threads_connected":
                result["connections"] = val
            elif name == "Threads_running":
                result["threadsRunning"] = val
            elif name == "Questions":
                result["queries"] = val
            elif name == "Slow_queries":
                result["slowQueries"] = val
    except Exception:
        logger.exception("查询 MySQL 全局状态失败")

    try:
        row = (await db.execute(text("SHOW VARIABLES LIKE 'max_connections'"))).first()
        if row and str(row[1]).isdigit():
            result["maxConnections"] = int(row[1])
    except Exception:
        logger.exception("查询 MySQL max_connections 失败")

    try:
        row = (await db.execute(text(
            "SELECT COUNT(*) FROM information_schema.tables WHERE table_schema = DATABASE()"
        ))).first()
        if row:
            result["tableCount"] = int(row[0])
    except Exception:
        logger.exception("查询 MySQL 表数量失败")

    return result


# ========== Redis 信息（dashboard 用）==========


# 解析 Redis INFO 文本为 dict（跳过空行/注释行）
def _parse_redis_info(info: str) -> dict[str, str]:
    result: dict[str, str] = {}
    for raw_line in info.splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split(":", 1)
        if len(parts) == 2:
            result[parts[0]] = parts[1]
    return result


async def get_redis_info() -> dict:
    result = {
        "dbSize": 0,
        "commandStats": [],
        "info": {},
    }

    try:
        result["dbSize"] = await redis.dbsize()
    except Exception:
        logger.exception("查询 Redis dbSize 失败")

    try:
        info_str = await redis.info()
        if isinstance(info_str, dict):
            # redis-py 默认把 INFO 解析成 dict，键值即 info_map
            info_map = {k: str(v) for k, v in info_str.items()}
        else:
            info_map = _parse_redis_info(info_str)
    except Exception:
        logger.exception("查询 Redis INFO 失败")
        return result

    hits = int(info_map["keyspace_hits"]) if str(info_map.get("keyspace_hits", "")).isdigit() else 0
    misses = int(info_map["keyspace_misses"]) if str(info_map.get("keyspace_misses", "")).isdigit() else 0
    result["commandStats"] = [
        {"name": "命中成功", "value": hits},
        {"name": "命中失败", "value": misses},
    ]

    max_mem = info_map.get("maxmemory_human") or "0B"
    result["info"] = {
        "redis_version": info_map.get("redis_version", ""),
        "redis_mode": info_map.get("redis_mode", ""),
        "tcp_port": info_map.get("tcp_port", ""),
        "connected_clients": info_map.get("connected_clients", ""),
        "uptime_in_days": info_map.get("uptime_in_days", ""),
        "used_memory_human": info_map.get("used_memory_human", ""),
        "used_cpu_user_children": info_map.get("used_cpu_user_children", ""),
        "maxmemory_human": max_mem,
        "aof_enabled": info_map.get("aof_enabled", ""),
        "rdb_last_bgsave_status": info_map.get("rdb_last_bgsave_status", ""),
        "instantaneous_input_kbps": info_map.get("instantaneous_input_kbps", ""),
        "instantaneous_output_kbps": info_map.get("instantaneous_output_kbps", ""),
    }

    return result


# ========== Process 信息（本进程，dashboard 用）==========


# 本进程 RSS（/proc/self/status VmRSS，kB → bytes）
def _read_self_rss() -> int:
    try:
        with open("/proc/self/status") as f:
            for line in f:
                if line.startswith("VmRSS:"):
                    return int(line.split()[1]) * 1024
    except OSError:
        pass
    return 0


def get_process_info() -> dict:
    rss = _read_self_rss()
    return {
        "memoryRss": rss,
        "heapUsed": rss,
        "heapTotal": rss,
        "heapSys": rss,
        "numGoroutine": 0,
        "numGC": 0,
        "gcPauseTotal": 0,
        "uptime": int(time.time() - _PROCESS_START_TS),
    }


# ========== Cluster 聚合（读 worker.py 写的快照 key）==========


# 列出所有在线 worker：读注册 Hash，按心跳 key 存在判定在线（惰性跳过无心跳的），含本进程
async def _list_online_workers() -> list[dict]:
    all_workers = await redis.hgetall(WORKERS_KEY)
    workers: list[dict] = []
    for worker_id, raw in all_workers.items():
        if worker_id != worker.WORKER_ID:
            # 远端 worker 须有心跳才算在线
            if not await redis.exists(worker_heartbeat_key(worker_id)):
                continue
        try:
            info = json.loads(raw)
        except Exception:
            logger.exception("解析 worker 注册信息失败")
            continue
        workers.append({
            "id": worker_id,
            "lang": info.get("lang", ""),
            "pid": info.get("pid", 0),
            "hostname": info.get("hostname", ""),
            "startedAt": info.get("startedAt", ""),
        })
    return workers


# 集群指标聚合（对齐 Go GetAllWorkerMetrics）：本进程内存 process 快照，远端读 Redis snapshot:process / snapshot:slots
async def get_all_worker_metrics() -> dict:
    worker_list = await _list_online_workers()
    metrics: dict[str, dict] = {worker.WORKER_ID: get_process_info()}
    slots: dict[str, dict] = {}

    for item in worker_list:
        worker_id = item["id"]
        if worker_id == worker.WORKER_ID:
            continue
        raw = await redis.get(worker_snapshot_key(worker_id, "process"))
        if raw:
            try:
                metrics[worker_id] = json.loads(raw)
            except Exception:
                logger.exception("解析 worker 进程快照失败")
        slots_raw = await redis.get(worker_snapshot_key(worker_id, "slots"))
        if slots_raw:
            try:
                slot_data = json.loads(slots_raw)
            except Exception:
                logger.exception("解析 worker 并发槽快照失败")
                continue
            # 兼容两种格式：Go 版 {totalConcurrent,totalWaiting}；NestJS 版 {slots:[{k,c}],waiting:[{k,w}]}
            if "totalConcurrent" in slot_data:
                slots[worker_id] = slot_data
            elif "slots" in slot_data:
                total_conc = sum(int(s.get("c", 0)) for s in slot_data.get("slots", []) if isinstance(s, dict))
                total_wait = sum(int(w.get("w", 0)) for w in slot_data.get("waiting", []) if isinstance(w, dict))
                slots[worker_id] = {"totalConcurrent": total_conc, "totalWaiting": total_wait}

    workers = []
    for item in worker_list:
        worker_id = item["id"]
        workers.append({
            "id": worker_id,
            "lang": item["lang"],
            "pid": item["pid"],
            "hostname": item["hostname"],
            "startedAt": item["startedAt"],
            "hasMetrics": worker_id in metrics,
            "hasSlots": worker_id in slots,
        })

    return {"workers": workers, "metrics": metrics, "slots": slots}
