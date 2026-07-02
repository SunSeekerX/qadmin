# ClickHouse 共享客户端（对齐 NestJS src/shared/clickhouse.service.ts）
# 走 HTTP 接口(8123)，httpx async POST SQL + JSONEachRow 拿 JSON，零 native 依赖（不引 clickhouse-connect）
# CH 弱依赖化：启动探活失败不阻塞启动（CH 仅分析库，随时可丢，禁止业务依赖），后台 30s 重试探活直到成功
# 未就绪期间 query/command 快速抛 ClickHouseUnavailable（与运行中 CH 故障同一错误形态）
# 运行中瞬时失败不回翻 available（HTTP 每请求独立，CH 恢复后自动通，已有 8s 读超时降级）
import asyncio
import json
import traceback

import httpx

from app.core.config import settings
from app.core.response import ClickHouseUnavailable

# 统计读查询超时(8s)：CH 仅用于分析(可丢)，故障/过载时快速失败降级，不被长超时拖垮请求
_READ_TIMEOUT = 8.0
# 探活超时(5s)：启动期/后台重试都用 5s 快速判定，不让 CH 故障拖慢启动
_PROBE_TIMEOUT = 5.0
# 后台重试探活间隔
_RETRY_INTERVAL = 30

# CH HTTP 鉴权走头部，避免凭据进 URL/日志
_AUTH_HEADERS = {"X-ClickHouse-User": settings.clickhouse_user, "X-ClickHouse-Key": settings.clickhouse_password}

_available = False
_probe_task: asyncio.Task | None = None


def is_available() -> bool:
    return _available


# 探活：SELECT 1 成功即置 available，仅做"未就绪 → 就绪"单向翻转
async def _probe() -> None:
    global _available
    try:
        async with httpx.AsyncClient(timeout=_PROBE_TIMEOUT) as http:
            res = await http.post(
                settings.clickhouse_url,
                params={"database": settings.clickhouse_database, "default_format": "JSONEachRow"},
                headers=_AUTH_HEADERS,
                content="SELECT 1",
            )
            res.raise_for_status()
        _available = True
        print("[clickhouse] connected database=" + settings.clickhouse_database)
    except Exception as e:
        traceback.print_exc()
        print(f"[clickhouse] probe failed err={e}")


# 后台重试循环：探活成功即退出
async def _retry_loop() -> None:
    while not _available:
        await asyncio.sleep(_RETRY_INTERVAL)
        await _probe()


# 启动：先探活一次，未就绪则起后台 30s 重试，绝不阻塞启动
async def start() -> None:
    global _probe_task
    await _probe()
    if not _available:
        print("[clickhouse] unavailable on startup, service continues, retry every 30s")
        _probe_task = asyncio.create_task(_retry_loop())


async def stop() -> None:
    if _probe_task and not _probe_task.done():
        _probe_task.cancel()


# 查询：返回 list[dict]。未就绪/失败/超时统一抛 ClickHouseUnavailable（由 main 映射 HTTP 503，不伪装成空/0）
# params 走 CH HTTP param_<name>，SQL 内用 {name:Type} 占位，防注入
async def query(sql: str, params: dict | None = None) -> list[dict]:
    if not _available:
        raise ClickHouseUnavailable()
    req_params = {"database": settings.clickhouse_database, "default_format": "JSONEachRow"}
    if params:
        for k, v in params.items():
            req_params[f"param_{k}"] = str(v)
    try:
        async with httpx.AsyncClient(timeout=_READ_TIMEOUT) as http:
            res = await http.post(settings.clickhouse_url, params=req_params, headers=_AUTH_HEADERS, content=sql)
            res.raise_for_status()
        return [json.loads(line) for line in res.text.splitlines() if line.strip()]
    except Exception as e:
        traceback.print_exc()
        print(f"[clickhouse] query failed sql={sql[:200]} err={e}")
        raise ClickHouseUnavailable()


# 批量写入：INSERT INTO <table> FORMAT JSONEachRow + 每行一个 JSON（对齐 NestJS insert/insertAsync）
# 未就绪/连接失败抛 ClickHouseUnavailable，CH 返回的 SQL 错误抛 RuntimeError（由调用方 flush 回填重试）
# 等 CH 响应（确认落盘）：flush 据此判定成败决定是否回填；空行直接返回
async def insert(table: str, rows: list[dict]) -> None:
    if not rows:
        return
    if not _available:
        raise ClickHouseUnavailable()
    body = "\n".join(json.dumps(r, ensure_ascii=False) for r in rows)
    sql = f"INSERT INTO {table} FORMAT JSONEachRow\n{body}"
    try:
        async with httpx.AsyncClient(timeout=_READ_TIMEOUT) as http:
            res = await http.post(settings.clickhouse_url, params={"database": settings.clickhouse_database}, headers=_AUTH_HEADERS, content=sql)
    except Exception as e:
        traceback.print_exc()
        print(f"[clickhouse] insert connect failed table={table} rows={len(rows)} err={e}")
        raise ClickHouseUnavailable()
    if res.status_code >= 400:
        raise RuntimeError(res.text.strip())


# 执行 DDL / 无返回命令。未就绪/连接失败抛 ClickHouseUnavailable；CH 返回的 SQL 错误抛 RuntimeError(供 executeDdl 逐条记录)
async def command(sql: str) -> None:
    if not _available:
        raise ClickHouseUnavailable()
    try:
        async with httpx.AsyncClient(timeout=_READ_TIMEOUT) as http:
            res = await http.post(settings.clickhouse_url, params={"database": settings.clickhouse_database}, headers=_AUTH_HEADERS, content=sql)
    except Exception as e:
        traceback.print_exc()
        print(f"[clickhouse] command connect failed err={e}")
        raise ClickHouseUnavailable()
    if res.status_code >= 400:
        # CH 返回的 SQL/DDL 错误：抛 RuntimeError，executeDdl 捕获后记进 errors（不视为 CH 不可用）
        raise RuntimeError(res.text.strip())
