# ClickHouse 监控路由（对齐 NestJS mon_clickhouse.controller.ts，路径 /monitor/clickhouse）
# 9 端点：tables / columns/{tableName} / data/{tableName}(分页) / create-sql/{tableName}
#   / ddl-content / schema-snapshot / schema-diff / execute-ddl(POST)
# 权限：读端点 monitor:clickhouse:list；execute-ddl monitor:clickhouse:ddl
# CH 不可用时由 service 抛 ClickHouseUnavailable → main 映射 HTTP 503（不伪装成空/0）
from typing import Optional

from fastapi import APIRouter, Depends, Query

from app.common.deps import require_perm
from app.core.response import ok_data
from app.modules.monitor import mon_clickhouse_service

router = APIRouter()


# GET /monitor/clickhouse/tables — 表概览
@router.get("/monitor/clickhouse/tables", dependencies=[Depends(require_perm("monitor:clickhouse:list"))])
async def get_tables():
    return ok_data(await mon_clickhouse_service.get_tables())


# GET /monitor/clickhouse/columns/{tableName} — 列信息
@router.get("/monitor/clickhouse/columns/{tableName}", dependencies=[Depends(require_perm("monitor:clickhouse:list"))])
async def get_columns(tableName: str):
    return ok_data(await mon_clickhouse_service.get_columns(tableName))


# GET /monitor/clickhouse/data/{tableName} — 分页查表数据（过滤 + 排序）
@router.get("/monitor/clickhouse/data/{tableName}", dependencies=[Depends(require_perm("monitor:clickhouse:list"))])
async def get_table_data(
    tableName: str,
    pageNum: Optional[int] = Query(default=None),
    pageSize: Optional[int] = Query(default=None),
    filterColumn: Optional[str] = None,
    filterValue: Optional[str] = None,
    filterMode: Optional[str] = None,
    orderByColumn: Optional[str] = None,
    isAsc: Optional[str] = None,
):
    take = pageSize or 0
    skip = (pageNum - 1) * pageSize if pageNum and pageSize else 0
    query = {
        "take": take,
        "skip": skip,
        "filterColumn": filterColumn,
        "filterValue": filterValue,
        "filterMode": filterMode,
        "orderByColumn": orderByColumn,
        "isAsc": isAsc,
    }
    return ok_data(await mon_clickhouse_service.get_table_data(tableName, query))


# GET /monitor/clickhouse/create-sql/{tableName} — 建表语句
@router.get("/monitor/clickhouse/create-sql/{tableName}", dependencies=[Depends(require_perm("monitor:clickhouse:list"))])
async def get_create_sql(tableName: str):
    return ok_data(await mon_clickhouse_service.get_create_sql(tableName))


# GET /monitor/clickhouse/ddl-content — DDL 文件内容
@router.get("/monitor/clickhouse/ddl-content", dependencies=[Depends(require_perm("monitor:clickhouse:list"))])
async def get_ddl_content():
    return ok_data(mon_clickhouse_service.get_ddl_content())


# GET /monitor/clickhouse/schema-snapshot — schema 快照
@router.get("/monitor/clickhouse/schema-snapshot", dependencies=[Depends(require_perm("monitor:clickhouse:list"))])
async def get_schema_snapshot():
    return ok_data(await mon_clickhouse_service.get_schema_snapshot())


# GET /monitor/clickhouse/schema-diff — DDL 与实际库 schema 比对
@router.get("/monitor/clickhouse/schema-diff", dependencies=[Depends(require_perm("monitor:clickhouse:list"))])
async def get_schema_diff():
    return ok_data(await mon_clickhouse_service.get_schema_diff())


# POST /monitor/clickhouse/execute-ddl — 执行 DDL（建表 + 自动补列）
@router.post("/monitor/clickhouse/execute-ddl", dependencies=[Depends(require_perm("monitor:clickhouse:ddl"))])
async def execute_ddl():
    return ok_data(await mon_clickhouse_service.execute_ddl())
