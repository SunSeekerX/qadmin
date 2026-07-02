# 文件模块服务（对齐 NestJS FileService）；file_config / file 均为全局表，无租户隔离
# 存储配置 CRUD + 主配置切换 + 文件上传/下载/列表/删除
import os
import uuid

from sqlalchemy import delete, func, select, update

from app.core.response import ApiException
from app.libs import utc_now
from app.modules.infra.file.file_entities import FileConfig, FileRecord
from app.modules.infra.file.file_storage import create_storage

# L1 进程内缓存主配置（对齐 NestJS masterCache），配置变更时置空，每实例一份
_master_cache: FileConfig | None = None
_supported_master_storages = {"local"}

# config 内密钥子键（出参打码 + 入参留空保持原值，对齐 NestJS maskConfig/mergeConfigSecrets）
_SECRET_KEYS = ("accessKey", "secretKey", "password")
_MASK = "******"


# 是否为打码值或空（对齐 NestJS isMaskedOrEmpty：空 或 全为星号）
def _is_masked_or_empty(value) -> bool:
    return not value or (isinstance(value, str) and bool(value) and set(value) == {"*"})


# config 内密钥子键出参打码（不影响 endpoint/bucket/host 等可见字段，对齐 NestJS maskConfig）
def _mask_config(config) -> dict:
    if not isinstance(config, dict):
        return config
    masked = dict(config)
    for key in _SECRET_KEYS:
        if masked.get(key):
            masked[key] = _MASK
    return masked


# 更新时 config 内密钥子键若留空/打码值，保持原值不覆盖（对齐 NestJS mergeConfigSecrets）
def _merge_config_secrets(incoming, existing) -> dict:
    merged = dict(incoming) if isinstance(incoming, dict) else {}
    existing = existing if isinstance(existing, dict) else {}
    for key in _SECRET_KEYS:
        if _is_masked_or_empty(merged.get(key)):
            merged[key] = existing.get(key)
    return merged


# 配置行转 dict（字段平铺，对齐 NestJS 直接返回实体；config 内密钥子键出参打码）
def _config_to_dict(row: FileConfig) -> dict:
    return {
        "id": row.id,
        "name": row.name,
        "storage": row.storage,
        "config": _mask_config(row.config),
        "master": row.master,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 文件记录行转 dict
def _record_to_dict(row: FileRecord) -> dict:
    return {
        "id": row.id,
        "configId": row.config_id,
        "name": row.name,
        "path": row.path,
        "url": row.url,
        "type": row.type,
        "size": row.size,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# ========== 存储配置 ==========


# 取主配置（先读 L1，缺失回源 DB，找不到报错）；返回实体供存储策略读取
async def get_master_config(db) -> FileConfig:
    global _master_cache
    if _master_cache is None:
        _master_cache = (await db.execute(select(FileConfig).where(FileConfig.master == "1"))).scalar_one_or_none()
    if _master_cache is None:
        raise ApiException("未配置主文件存储，请先在文件配置中设置主配置")
    return _master_cache


# 失效 L1 主配置缓存
def _clear_master_cache() -> None:
    global _master_cache
    _master_cache = None


# 分页查询存储配置（name 模糊，createTime 升序，对齐 configList）
async def config_list(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(FileConfig)
    if query.get("name"):
        stmt = stmt.where(FileConfig.name.like(f"%{query['name']}%"))
    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    stmt = stmt.order_by(FileConfig.create_time.asc()).offset(skip).limit(page_size)
    rows = (await db.execute(stmt)).scalars().all()
    return [_config_to_dict(row) for row in rows], total


# 新增存储配置（master 缺省 '0'，时间显式控制）
async def add_config(db, dto: dict, oper: str) -> None:
    if dto.get("master") == "1" and dto.get("storage") not in _supported_master_storages:
        raise ApiException("当前仅支持 local 存储类型作为主配置")
    now = utc_now()
    row = FileConfig(
        name=dto["name"],
        storage=dto.get("storage") or "local",
        config=dto["config"],
        master=dto.get("master") or "0",
        create_by=oper,
        update_by=oper,
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.flush()
    _clear_master_cache()


# 编辑存储配置（存在校验后更新，update_time 显式控制）
async def update_config(db, dto: dict, oper: str) -> None:
    config_id = dto["id"]
    exist = (await db.execute(select(FileConfig).where(FileConfig.id == config_id))).scalar_one_or_none()
    if not exist:
        raise ApiException("存储配置不存在")
    if dto.get("master") == "1" and dto.get("storage") not in _supported_master_storages:
        raise ApiException("当前仅支持 local 存储类型作为主配置")
    # config 内密钥子键留空/打码值时保持原值不覆盖（对齐 NestJS mergeConfigSecrets）
    config = _merge_config_secrets(dto["config"], exist.config)
    await db.execute(
        update(FileConfig)
        .where(FileConfig.id == config_id)
        .values(
            name=dto["name"],
            storage=dto["storage"],
            config=config,
            master=dto["master"],
            update_by=oper,
            update_time=utc_now(),
        )
    )
    _clear_master_cache()


# 设为主配置（先清掉所有主标记，再仅此一个为主，对齐 setMaster）
async def set_master(db, config_id: int, oper: str) -> None:
    exist = (await db.execute(select(FileConfig).where(FileConfig.id == config_id))).scalar_one_or_none()
    if not exist:
        raise ApiException("存储配置不存在")
    if exist.storage not in _supported_master_storages:
        raise ApiException("当前仅支持 local 存储类型作为主配置")
    now = utc_now()
    await db.execute(update(FileConfig).where(FileConfig.master == "1").values(master="0", update_by=oper, update_time=now))
    await db.execute(update(FileConfig).where(FileConfig.id == config_id).values(master="1", update_by=oper, update_time=now))
    _clear_master_cache()


# 删除存储配置（id 数组，一条 SQL）
async def delete_config(db, ids: list[int]) -> None:
    if not ids:
        return
    await db.execute(delete(FileConfig).where(FileConfig.id.in_(ids)))
    _clear_master_cache()


# ========== 文件 ==========


# 上传：走主配置，按日期 + UUID 生成 key，落存储 + 记录（对齐 upload）
async def upload(db, original_name: str, content: bytes, mime: str, oper: str) -> dict:
    if not content and not original_name:
        raise ApiException("未接收到上传文件")
    config = await get_master_config(db)
    storage = create_storage(config.storage, config.config)
    # 北京时间日期目录（对齐前端展示口径），扩展名沿用原文件
    from app.libs import format_biz_time

    date_dir = format_biz_time(utc_now())[:10].replace("-", "/")
    ext = os.path.splitext(original_name)[1]
    storage_path = f"{date_dir}/{uuid.uuid4().hex}{ext}"
    url = await storage.upload(storage_path, content, mime)
    now = utc_now()
    row = FileRecord(
        config_id=config.id,
        name=original_name,
        path=storage_path,
        url=url,
        type=mime or "",
        size=len(content),
        create_by=oper,
        update_by=oper,
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.flush()
    return {"id": row.id, "name": row.name, "url": row.url, "size": row.size}


# 下载：取记录对应存储的内容（对齐 getContent），返回 (记录 dict, 内容 bytes)
async def get_content(db, file_id: int) -> tuple[dict, bytes]:
    record = (await db.execute(select(FileRecord).where(FileRecord.id == file_id))).scalar_one_or_none()
    if not record:
        raise ApiException("文件不存在")
    config = (await db.execute(select(FileConfig).where(FileConfig.id == record.config_id))).scalar_one_or_none()
    if not config:
        raise ApiException("文件存储配置不存在")
    storage = create_storage(config.storage, config.config)
    content = await storage.get_content(record.path)
    return _record_to_dict(record), content


# 分页查询文件（name 模糊，id 降序，对齐 fileList）
async def file_list(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(FileRecord)
    if query.get("name"):
        stmt = stmt.where(FileRecord.name.like(f"%{query['name']}%"))
    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    stmt = stmt.order_by(FileRecord.id.desc()).offset(skip).limit(page_size)
    rows = (await db.execute(stmt)).scalars().all()
    return [_record_to_dict(row) for row in rows], total


# 删除文件：先删各自存储再删记录（对齐 deleteFile，配置按 config_id 一次性查回）
async def delete_file(db, ids: list[int]) -> None:
    if not ids:
        return
    records = (await db.execute(select(FileRecord).where(FileRecord.id.in_(ids)))).scalars().all()
    config_ids = list({record.config_id for record in records})
    config_map: dict[int, FileConfig] = {}
    if config_ids:
        configs = (await db.execute(select(FileConfig).where(FileConfig.id.in_(config_ids)))).scalars().all()
        config_map = {config.id: config for config in configs}
    for record in records:
        config = config_map.get(record.config_id)
        if config:
            await create_storage(config.storage, config.config).delete(record.path)
    await db.execute(delete(FileRecord).where(FileRecord.id.in_(ids)))
