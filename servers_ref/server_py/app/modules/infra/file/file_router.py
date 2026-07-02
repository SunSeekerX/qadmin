# 文件模块路由（对齐 NestJS FileController，路径绝对 /infra/file/* 与 /infra/file-config 段）
# 注意：NestJS 路由前缀是 'infra/file'，存储配置走 config 子段（config/list、config、config/:id/master、config/:ids）
# 静态/具体路径必须声明在动态段之前，避免 list / download / config 被 /{ids} 吞掉
from typing import Optional

from fastapi import APIRouter, Depends, File, Query, Response, UploadFile
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import require_perm
from app.common.oper_log import oper_log
from app.core.redis_keys import AdminKeys
from app.core.response import ok, ok_data, ok_page
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.infra.file import file_service
from app.modules.infra.file.file_dto import FileConfigAddDto, FileConfigUpdateDto

router = APIRouter()


# 取操作人 userName（对齐 config_router._oper_name）
async def _oper_name(user: dict) -> str:
    name = await redis.get(AdminKeys.name(user["userId"]))
    return name or ""


# 上传文件（multipart/form-data，字段名 file；返回平铺 data {id,name,url,size}，对齐 NestJS { data: {...} }）
# 权限串对齐 NestJS：@RequiresPermissions('infra:file:add')
@router.post("/infra/file/upload")
async def upload(
    file: UploadFile = File(...),
    user: dict = Depends(require_perm("infra:file:add")),
    db: AsyncSession = Depends(get_db),
):
    content = await file.read()
    data = await file_service.upload(db, file.filename or "", content, file.content_type or "", await _oper_name(user))
    return ok_data(data)


# 下载文件（对齐 NestJS @RequiresPermissions('infra:file:query')）；流式返回二进制，附文件名
@router.get("/infra/file/download/{file_id}", dependencies=[Depends(require_perm("infra:file:query"))])
async def download(file_id: int, db: AsyncSession = Depends(get_db)):
    from urllib.parse import quote

    record, content = await file_service.get_content(db, file_id)
    headers = {
        "Content-Disposition": f"attachment; filename=\"{quote(record['name'])}\"",
    }
    return Response(content=content, media_type=record["type"] or "application/octet-stream", headers=headers)


# ========== 存储配置（须在文件通用动态路由前声明，避免段冲突误判） ==========


# 分页查询存储配置
@router.get("/infra/file/config/list", dependencies=[Depends(require_perm("infra:file-config:query"))])
async def config_list(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    name: Optional[str] = None,
):
    rows, total = await file_service.config_list(db, {"pageNum": pageNum, "pageSize": pageSize, "name": name})
    return ok_page(rows, total)


# 新增存储配置
@router.post("/infra/file/config", dependencies=[Depends(oper_log("文件存储配置", "2"))])
async def add_config(
    body: FileConfigAddDto,
    user: dict = Depends(require_perm("infra:file-config:add")),
    db: AsyncSession = Depends(get_db),
):
    await file_service.add_config(db, body.model_dump(), await _oper_name(user))
    return ok()


# 编辑存储配置
@router.put("/infra/file/config", dependencies=[Depends(oper_log("文件存储配置", "3"))])
async def update_config(
    body: FileConfigUpdateDto,
    user: dict = Depends(require_perm("infra:file-config:edit")),
    db: AsyncSession = Depends(get_db),
):
    await file_service.update_config(db, body.model_dump(), await _oper_name(user))
    return ok()


# 设为主配置
@router.put("/infra/file/config/{config_id}/master")
async def set_master(
    config_id: int,
    user: dict = Depends(require_perm("infra:file-config:edit")),
    db: AsyncSession = Depends(get_db),
):
    await file_service.set_master(db, config_id, await _oper_name(user))
    return ok()


# 删除存储配置（ids 逗号分隔）
@router.delete("/infra/file/config/{ids}", dependencies=[Depends(require_perm("infra:file-config:remove"))])
async def delete_config(ids: str, db: AsyncSession = Depends(get_db)):
    id_list = [int(x) for x in ids.split(",") if x]
    await file_service.delete_config(db, id_list)
    return ok()


# ========== 文件 ==========


# 分页查询文件
@router.get("/infra/file/list", dependencies=[Depends(require_perm("infra:file:query"))])
async def file_list(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    name: Optional[str] = None,
):
    rows, total = await file_service.file_list(db, {"pageNum": pageNum, "pageSize": pageSize, "name": name})
    return ok_page(rows, total)


# 删除文件（ids 逗号分隔，动态段，须声明在 config 段之后）
@router.delete("/infra/file/{ids}", dependencies=[Depends(require_perm("infra:file:remove")), Depends(oper_log("文件", "4"))])
async def delete_file(ids: str, db: AsyncSession = Depends(get_db)):
    id_list = [int(x) for x in ids.split(",") if x]
    await file_service.delete_file(db, id_list)
    return ok()
