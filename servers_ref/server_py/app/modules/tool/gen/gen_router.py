# 代码生成路由（对齐 NestJS GenController，路径相对 /tool/gen）
# 静态/具体段（list、db/list、preview/、genCode/、synchDb/、importTable）必须声明在 /{tableId} 之前，避免被路径参数吞掉
from typing import Optional

from fastapi import APIRouter, Depends, Query, Response
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import require_perm
from app.common.oper_log import oper_log
from app.core.response import ok, ok_data, ok_page
from app.db.session import get_db
from app.modules.tool.gen import gen_service
from app.modules.tool.gen.gen_dto import UpdateGenTableDto

router = APIRouter()


# 已导入的生成表分页
@router.get("/tool/gen/list", dependencies=[Depends(require_perm("tool:gen:list"))])
async def list_tables(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    tableName: Optional[str] = None,
    tableComment: Optional[str] = None,
):
    query = {"pageNum": pageNum, "pageSize": pageSize, "tableName": tableName, "tableComment": tableComment}
    rows, total = await gen_service.list_tables(db, query)
    return ok_page(rows, total)


# 数据库待导入表分页（information_schema，排除已导入）
@router.get("/tool/gen/db/list", dependencies=[Depends(require_perm("tool:gen:list"))])
async def list_db_tables(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    tableName: Optional[str] = None,
    tableComment: Optional[str] = None,
):
    query = {"pageNum": pageNum, "pageSize": pageSize, "tableName": tableName, "tableComment": tableComment}
    rows, total = await gen_service.list_db_tables(db, query)
    return ok_page(rows, total)


# 预览生成代码：返回 { 路径: 源码 }
@router.get("/tool/gen/preview/{tableId}", dependencies=[Depends(require_perm("tool:gen:preview"))])
async def preview(tableId: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await gen_service.preview(db, tableId))


# 生成代码到磁盘（对齐 NestJS genCode：返回 {code,msg,data:{path}}）
@router.get("/tool/gen/genCode/{tableName}", dependencies=[Depends(require_perm("tool:gen:code")), Depends(oper_log("代码生成", "1"))])
async def gen_code(tableName: str, db: AsyncSession = Depends(get_db)):
    return ok_data(await gen_service.gen_code(db, tableName))


# 批量生成代码打包 zip 下载（tables=a,b 查询参数），静态段须在 /{tableId} 之前声明
@router.get("/tool/gen/batchGenCode", dependencies=[Depends(require_perm("tool:gen:code")), Depends(oper_log("代码生成", "1"))])
async def batch_gen_code(tables: str = Query(""), db: AsyncSession = Depends(get_db)):
    table_names = [t for t in tables.split(",") if t]
    data = await gen_service.batch_gen_code(db, table_names)
    headers = {"Content-Disposition": 'attachment; filename="qadmin.zip"'}
    return Response(content=data, media_type="application/zip", headers=headers)


# 同步数据库结构
@router.get("/tool/gen/synchDb/{tableName}", dependencies=[Depends(require_perm("tool:gen:edit"))])
async def synch_db(tableName: str, db: AsyncSession = Depends(get_db)):
    await gen_service.synch_db(db, tableName)
    return ok()


# 导入表（tables=a,b 查询参数）
@router.post("/tool/gen/importTable", dependencies=[Depends(require_perm("tool:gen:import")), Depends(oper_log("代码生成", "7"))])
async def import_table(tables: str = Query(""), db: AsyncSession = Depends(get_db)):
    table_names = [t for t in tables.split(",") if t]
    await gen_service.import_tables(db, table_names)
    return ok()


# 修改生成配置（表 + 字段）
@router.put("/tool/gen", dependencies=[Depends(require_perm("tool:gen:edit")), Depends(oper_log("代码生成", "3"))])
async def update(body: UpdateGenTableDto, db: AsyncSession = Depends(get_db)):
    await gen_service.update(db, body.model_dump())
    return ok()


# 删除生成配置（tableIds=a,b）
@router.delete("/tool/gen/{tableIds}", dependencies=[Depends(require_perm("tool:gen:remove")), Depends(oper_log("代码生成", "4"))])
async def delete(tableIds: str, db: AsyncSession = Depends(get_db)):
    ids = [int(x) for x in tableIds.split(",") if x]
    await gen_service.remove(db, ids)
    return ok()


# 表 + 字段详情（editTable 用：data = { info, rows, tables }）
# 动态段必须最后声明，避免吞掉 list/db/preview/genCode/synchDb 等静态段
@router.get("/tool/gen/{tableId}", dependencies=[Depends(require_perm("tool:gen:query"))])
async def get_info(tableId: int, db: AsyncSession = Depends(get_db)):
    table = await gen_service.get_info(db, tableId)
    return ok_data({"info": table, "rows": table.get("columns") or [], "tables": []})
