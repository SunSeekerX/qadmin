# 字典服务：对齐 NestJS DictService
# 两表均为全局表（无 tenant_id），查询/删除不加 tenant_clause
# 缓存：字典数据按 qadmin:sys:dict:{dictType}（SysKeys.dict）缓存，refreshCache 清所有 qadmin:sys:dict:*
import json
from datetime import timedelta

from sqlalchemy import delete, func, select

from app.core.redis_keys import SysKeys
from app.core.response import ApiException
from app.infra.redis import redis
from app.libs import parse_time_string, utc_now
from app.modules.system.dict_entities import DictData, DictType


# 字典类型行 -> 平铺 dict
def _type_to_dict(row: DictType) -> dict:
    return {
        "dictId": row.dict_id,
        "dictName": row.dict_name,
        "dictType": row.dict_type,
        "status": row.status,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 字典数据行 -> 平铺 dict
def _data_to_dict(row: DictData) -> dict:
    return {
        "dictCode": row.dict_code,
        "dictSort": row.dict_sort,
        "dictLabel": row.dict_label,
        "dictValue": row.dict_value,
        "cssClass": row.css_class,
        "listClass": row.list_class,
        "isDefault": row.is_default,
        "status": row.status,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# ========== 字典类型 ==========

# 分页查询字典类型（params.beginTime/endTime 北京时间字符串转 UTC 后 Between）
async def list_dict_type(db, query: dict) -> tuple[list[dict], int]:
    conditions = []
    if query.get("dictName"):
        conditions.append(DictType.dict_name.like(f"%{query['dictName']}%"))
    if query.get("dictType"):
        conditions.append(DictType.dict_type.like(f"%{query['dictType']}%"))
    if query.get("status"):
        conditions.append(DictType.status == query["status"])
    params = query.get("params")
    if params and params.get("beginTime") and params.get("endTime"):
        begin = parse_time_string(params["beginTime"])
        # endTime 加一天与 NestJS moment().add(1,'day') 对齐
        end = parse_time_string(params["endTime"]) + timedelta(days=1)
        conditions.append(DictType.create_time.between(begin, end))

    total = (await db.execute(select(func.count()).select_from(DictType).where(*conditions))).scalar_one()
    page_num = query.get("pageNum", 1)
    page_size = query.get("pageSize", 10)
    stmt = (
        select(DictType)
        .where(*conditions)
        .order_by(DictType.create_time.asc())
        .offset((page_num - 1) * page_size)
        .limit(page_size)
    )
    rows = (await db.execute(stmt)).scalars().all()
    return [_type_to_dict(row) for row in rows], total


# 导出字典类型：复用 list_dict_type 筛选条件，不分页取全量（对齐 NestJS take=0）
async def list_type_for_export(db, query: dict) -> list[dict]:
    conditions = []
    if query.get("dictName"):
        conditions.append(DictType.dict_name.like(f"%{query['dictName']}%"))
    if query.get("dictType"):
        conditions.append(DictType.dict_type.like(f"%{query['dictType']}%"))
    if query.get("status"):
        conditions.append(DictType.status == query["status"])
    params = query.get("params")
    if params and params.get("beginTime") and params.get("endTime"):
        begin = parse_time_string(params["beginTime"])
        end = parse_time_string(params["endTime"]) + timedelta(days=1)
        conditions.append(DictType.create_time.between(begin, end))
    rows = (await db.execute(
        select(DictType).where(*conditions).order_by(DictType.create_time.asc())
    )).scalars().all()
    return [_type_to_dict(row) for row in rows]


# 取全部字典类型（optionselect 用，无分页）
async def list_all_dict_type(db) -> list[dict]:
    rows = (await db.execute(select(DictType).order_by(DictType.create_time.asc()))).scalars().all()
    return [_type_to_dict(row) for row in rows]


# 按 dictType 查类型（校验唯一用），exclude_id 排除自身
async def _find_type_by_dict_type(db, dict_type: str, exclude_id: int | None = None) -> DictType | None:
    conditions = [DictType.dict_type == dict_type]
    if exclude_id is not None:
        conditions.append(DictType.dict_id != exclude_id)
    return (await db.execute(select(DictType).where(*conditions))).scalar_one_or_none()


# 按 id 查字典类型
async def get_type_by_id(db, type_id: int) -> dict | None:
    row = (await db.execute(select(DictType).where(DictType.dict_id == type_id))).scalar_one_or_none()
    if not row:
        return None
    return _type_to_dict(row)


# 新增字典类型（dictType 唯一校验）
async def create_type(db, dto: dict, oper: str) -> None:
    if await _find_type_by_dict_type(db, dto["dictType"]):
        raise ApiException("该字典类型已存在，请更换")
    now = utc_now()
    row = DictType(
        dict_name=dto["dictName"],
        dict_type=dto["dictType"],
        status=dto.get("status", "0"),
        remark=dto.get("remark") or "",
        create_by=oper,
        update_by=oper,
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.commit()


# 编辑字典类型（dictType 唯一校验排除自身）
async def update_type(db, dto: dict, oper: str) -> None:
    if await _find_type_by_dict_type(db, dto["dictType"], dto["dictId"]):
        raise ApiException("该字典类型已存在，请更换")
    row = (await db.execute(select(DictType).where(DictType.dict_id == dto["dictId"]))).scalar_one_or_none()
    if not row:
        raise ApiException("字典类型不存在")
    row.dict_name = dto["dictName"]
    row.dict_type = dto["dictType"]
    row.status = dto.get("status", "0")
    if dto.get("remark") is not None:
        row.remark = dto["remark"]
    row.update_by = oper
    row.update_time = utc_now()
    await db.commit()


# 按 id 数组删除字典类型（存在字典值的类型禁止删除）
async def remove_type(db, ids: list[int]) -> None:
    used_ids = (await db.execute(
        select(DictData.dict_type_dict_id).where(DictData.dict_type_dict_id.in_(ids)).distinct()
    )).scalars().all()
    if used_ids:
        joined = "、".join(str(uid) for uid in used_ids)
        raise ApiException(f"字典编号为{joined}的字典存在字典值，请先删除字典值")
    await db.execute(delete(DictType).where(DictType.dict_id.in_(ids)))
    await db.commit()


# ========== 字典数据 ==========

# 分页查询字典数据（按 dictType join dict_type 取，按 dictSort、createTime 升序）
async def list_dict_data(db, query: dict) -> tuple[list[dict], int]:
    conditions = [DictType.dict_type == query["dictType"]]
    if query.get("status"):
        conditions.append(DictData.status == query["status"])
    if query.get("dictLabel"):
        conditions.append(DictData.dict_label.like(f"%{query['dictLabel']}%"))

    count_stmt = (
        select(func.count())
        .select_from(DictData)
        .join(DictType, DictData.dict_type_dict_id == DictType.dict_id)
        .where(*conditions)
    )
    total = (await db.execute(count_stmt)).scalar_one()
    page_num = query.get("pageNum", 1)
    page_size = query.get("pageSize", 10)
    stmt = (
        select(DictData)
        .join(DictType, DictData.dict_type_dict_id == DictType.dict_id)
        .where(*conditions)
        .order_by(DictData.dict_sort.asc(), DictData.create_time.asc())
        .offset((page_num - 1) * page_size)
        .limit(page_size)
    )
    rows = (await db.execute(stmt)).scalars().all()
    return [_data_to_dict(row) for row in rows], total


# 导出字典数据：复用 list_dict_data 筛选条件（dictType 必填），不分页取全量
async def list_data_for_export(db, query: dict) -> list[dict]:
    conditions = [DictType.dict_type == query["dictType"]]
    if query.get("status"):
        conditions.append(DictData.status == query["status"])
    if query.get("dictLabel"):
        conditions.append(DictData.dict_label.like(f"%{query['dictLabel']}%"))
    rows = (await db.execute(
        select(DictData)
        .join(DictType, DictData.dict_type_dict_id == DictType.dict_id)
        .where(*conditions)
        .order_by(DictData.dict_sort.asc(), DictData.create_time.asc())
    )).scalars().all()
    return [_data_to_dict(row) for row in rows]


# 按 dictType 取字典数据（排除停用），先查缓存命中直接返回，否则回源并回填缓存
async def get_data_by_dict_type(db, dict_type: str) -> list[dict]:
    cached = await redis.get(SysKeys.dict(dict_type))
    if cached:
        return json.loads(cached)
    stmt = (
        select(DictData)
        .join(DictType, DictData.dict_type_dict_id == DictType.dict_id)
        .where(DictType.status == "0", DictType.dict_type == dict_type, DictData.status == "0")
        .order_by(DictData.dict_sort.asc())
    )
    rows = (await db.execute(stmt)).scalars().all()
    result = [_data_to_dict(row) for row in rows]
    await redis.set(SysKeys.dict(dict_type), json.dumps(result, default=str))
    return result


# 按 dictCode 取单条字典数据，附带 dictType 字符串（对齐 NestJS findDictDataById）
async def get_data_by_id(db, dict_code: int) -> dict | None:
    row = (await db.execute(select(DictData).where(DictData.dict_code == dict_code))).scalar_one_or_none()
    if not row:
        return None
    result = _data_to_dict(row)
    dict_type_row = (await db.execute(
        select(DictType.dict_type).where(DictType.dict_id == row.dict_type_dict_id)
    )).scalar_one_or_none()
    result["dictType"] = dict_type_row
    return result


# 按 dictType + dictValue 查字典数据（键值唯一校验用），exclude_code 排除自身
async def _find_data_by_type_value(db, dict_type: str, dict_value: str, exclude_code: int | None = None) -> DictData | None:
    conditions = [DictType.dict_type == dict_type, DictData.dict_value == dict_value]
    if exclude_code is not None:
        conditions.append(DictData.dict_code != exclude_code)
    stmt = (
        select(DictData)
        .join(DictType, DictData.dict_type_dict_id == DictType.dict_id)
        .where(*conditions)
    )
    return (await db.execute(stmt)).scalar_one_or_none()


# 新增字典数据（键值唯一校验 + 绑定 dictTypeDictId）
async def create_data(db, dto: dict, oper: str) -> None:
    if await _find_data_by_type_value(db, dto["dictType"], dto["dictValue"]):
        raise ApiException("该数据键值已存在，请更换")
    dict_type_row = await _find_type_by_dict_type(db, dto["dictType"])
    now = utc_now()
    row = DictData(
        dict_sort=dto.get("dictSort", 0),
        dict_label=dto["dictLabel"],
        dict_value=dto["dictValue"],
        css_class=dto.get("cssClass"),
        list_class=dto.get("listClass"),
        is_default=dto.get("isDefault") or "N",
        status=dto.get("status", "0"),
        remark=dto.get("remark") or "",
        dict_type_dict_id=dict_type_row.dict_id if dict_type_row else None,
        create_by=oper,
        update_by=oper,
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.commit()


# 编辑字典数据（键值唯一校验排除自身 + 重绑 dictTypeDictId）
async def update_data(db, dto: dict, oper: str) -> None:
    if await _find_data_by_type_value(db, dto["dictType"], dto["dictValue"], dto["dictCode"]):
        raise ApiException("该数据键值已存在，请更换")
    row = (await db.execute(select(DictData).where(DictData.dict_code == dto["dictCode"]))).scalar_one_or_none()
    if not row:
        raise ApiException("字典数据不存在")
    dict_type_row = await _find_type_by_dict_type(db, dto["dictType"])
    row.dict_sort = dto.get("dictSort", 0)
    row.dict_label = dto["dictLabel"]
    row.dict_value = dto["dictValue"]
    row.css_class = dto.get("cssClass")
    row.list_class = dto.get("listClass")
    row.is_default = dto.get("isDefault") or "N"
    row.status = dto.get("status", "0")
    if dto.get("remark") is not None:
        row.remark = dto["remark"]
    row.dict_type_dict_id = dict_type_row.dict_id if dict_type_row else None
    row.update_by = oper
    row.update_time = utc_now()
    await db.commit()


# 按 dictCode 数组删除字典数据
async def remove_data(db, ids: list[int]) -> None:
    await db.execute(delete(DictData).where(DictData.dict_code.in_(ids)))
    await db.commit()


# ========== 缓存 ==========

# 清所有 qadmin:sys:dict:* 缓存（对齐 NestJS refreshCache，用 scan 替代 KEYS）
async def refresh_cache() -> None:
    keys_to_delete = []
    async for key in redis.scan_iter(match=SysKeys.dict("*"), count=100):
        keys_to_delete.append(key)
    if keys_to_delete:
        await redis.delete(*keys_to_delete)
