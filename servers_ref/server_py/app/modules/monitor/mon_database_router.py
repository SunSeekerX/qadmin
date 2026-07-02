# 数据库监控路由（Go/Rust 独有域，对齐 server_go monitor_handler.go database 段 / routes.go）
# 数据库行浏览=全库读(含凭据表)，锁超管 require_roles('admin')（对齐 NestJS/Go/Rust #8）；聚合资源指标仍走 monitor:resource:list
# 响应壳照 Go：Ok(data) -> ok_data(data)
from typing import Optional

from fastapi import APIRouter, Depends
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import require_roles
from app.core.response import ok_data
from app.db.session import get_db
from app.modules.monitor import mon_database_service

router = APIRouter()


# GET /monitor/database/tables — 表清单
@router.get("/monitor/database/tables", dependencies=[Depends(require_roles("admin"))])
async def list_tables(db: AsyncSession = Depends(get_db)):
    return ok_data(await mon_database_service.list_tables(db))


# GET /monitor/database/columns/{tableName} — 表列信息
@router.get("/monitor/database/columns/{tableName}", dependencies=[Depends(require_roles("admin"))])
async def get_columns(tableName: str, db: AsyncSession = Depends(get_db)):
    return ok_data(await mon_database_service.get_columns(db, tableName))


# GET /monitor/database/indexes/{tableName} — 表索引信息
@router.get("/monitor/database/indexes/{tableName}", dependencies=[Depends(require_roles("admin"))])
async def get_indexes(tableName: str, db: AsyncSession = Depends(get_db)):
    return ok_data(await mon_database_service.get_indexes(db, tableName))


# GET /monitor/database/data/{tableName} — 分页查表数据（过滤 + 排序）
@router.get("/monitor/database/data/{tableName}", dependencies=[Depends(require_roles("admin"))])
async def get_table_data(
    tableName: str,
    db: AsyncSession = Depends(get_db),
    pageNum: int = 1,
    pageSize: int = 100,
    filterColumn: Optional[str] = None,
    filterValue: Optional[str] = None,
    filterMode: str = "like",
    orderByColumn: Optional[str] = None,
    isAsc: Optional[str] = None,
):
    query = {
        "pageNum": pageNum,
        "pageSize": pageSize,
        "filterColumn": filterColumn,
        "filterValue": filterValue,
        "filterMode": filterMode,
        "orderByColumn": orderByColumn,
        "isAsc": isAsc,
    }
    return ok_data(await mon_database_service.get_table_data(db, tableName, query))


# GET /monitor/database/create-sql/{tableName} — 建表语句
@router.get("/monitor/database/create-sql/{tableName}", dependencies=[Depends(require_roles("admin"))])
async def get_create_sql(tableName: str, db: AsyncSession = Depends(get_db)):
    return ok_data(await mon_database_service.get_create_sql(db, tableName))
