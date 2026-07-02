# 参数设置服务（对齐 NestJS SysConfigService）；config 为全局表无租户隔离
from sqlalchemy import delete, func, select

from app.core.redis_keys import ConfigSyncKeys, SysKeys, SysRedisKeyTTL
from app.core.response import ApiException
from app.infra.redis import redis
from app.libs import parse_time_string, utc_now
from app.modules.system.config_entities import SysConfig


# 配置变更跨进程广播（对齐 NestJS broadcastConfigChange / Rust incr+publish）
# 多后端共享同一 Redis，改配置后必须 publish，让持有 L1 内存缓存的后端（NestJS）失效重载
# server_py 自身配置读直接走 Redis L2（lazy_find_by_config_key），无 L1，故只发不订阅
async def broadcast_config_change() -> None:
    version = await redis.incr(ConfigSyncKeys.version)
    await redis.publish(ConfigSyncKeys.refresh_channel, str(version))


# 行转 dict（字段平铺，对齐 NestJS 直接返回实体）
def _to_dict(row: SysConfig) -> dict:
    return {
        "configId": row.config_id,
        "configName": row.config_name,
        "configKey": row.config_key,
        "configValue": row.config_value,
        "configType": row.config_type,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 分页查询（configName/configKey 模糊，configType 精确，params 日期范围按 create_time）
async def list_config(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(SysConfig)
    if query.get("configName"):
        stmt = stmt.where(SysConfig.config_name.like(f"%{query['configName']}%"))
    if query.get("configKey"):
        stmt = stmt.where(SysConfig.config_key.like(f"%{query['configKey']}%"))
    if query.get("configType"):
        stmt = stmt.where(SysConfig.config_type == query["configType"])
    params = query.get("params")
    if params and params.get("beginTime") and params.get("endTime"):
        begin = parse_time_string(params["beginTime"])
        # 对齐 NestJS endTime + 1 天（覆盖当天整日）
        from datetime import timedelta

        end = parse_time_string(params["endTime"])
        if end is not None:
            end = end + timedelta(days=1)
        stmt = stmt.where(SysConfig.create_time.between(begin, end))

    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()

    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    rows = (await db.execute(stmt.offset(skip).limit(page_size))).scalars().all()
    return [_to_dict(row) for row in rows], total


# 导出查询：复用 list_config 的筛选条件，不分页取全量（对齐 NestJS take=0 导出全量）
async def list_for_export(db, query: dict) -> list[dict]:
    stmt = select(SysConfig)
    if query.get("configName"):
        stmt = stmt.where(SysConfig.config_name.like(f"%{query['configName']}%"))
    if query.get("configKey"):
        stmt = stmt.where(SysConfig.config_key.like(f"%{query['configKey']}%"))
    if query.get("configType"):
        stmt = stmt.where(SysConfig.config_type == query["configType"])
    params = query.get("params")
    if params and params.get("beginTime") and params.get("endTime"):
        from datetime import timedelta

        begin = parse_time_string(params["beginTime"])
        end = parse_time_string(params["endTime"])
        if end is not None:
            end = end + timedelta(days=1)
        stmt = stmt.where(SysConfig.create_time.between(begin, end))
    rows = (await db.execute(stmt)).scalars().all()
    return [_to_dict(row) for row in rows]


# 按 id 查询单条
async def get_by_id(db, config_id: int) -> dict | None:
    row = (await db.execute(select(SysConfig).where(SysConfig.config_id == config_id))).scalar_one_or_none()
    return _to_dict(row) if row else None


# 按 configKey 查重（排除自身 configId，对齐 findByConfigKey）
async def find_by_config_key(db, config_key: str, config_id: int | None = None) -> SysConfig | None:
    stmt = select(SysConfig).where(SysConfig.config_key == config_key)
    if config_id:
        stmt = stmt.where(SysConfig.config_id != config_id)
    return (await db.execute(stmt)).scalar_one_or_none()


# 新增（键名查重后插入，时间显式控制）
async def create(db, dto: dict, oper: str) -> None:
    if await find_by_config_key(db, dto["configKey"]):
        raise ApiException("参数键值已存在，请更换")
    now = utc_now()
    row = SysConfig(
        config_name=dto["configName"],
        config_key=dto["configKey"],
        config_value=dto["configValue"],
        config_type=dto.get("configType") or "N",
        remark=dto.get("remark") or "",
        create_by=oper,
        update_by=oper,
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.flush()
    # 删配置缓存 key 后广播，让持有 L1 缓存的后端失效重载（对齐 NestJS addOrUpdate）
    await redis.delete(SysKeys.config(dto["configKey"]))
    await broadcast_config_change()


# 修改（键名查重排除自身后更新，update_time 显式控制）
async def update(db, dto: dict, oper: str) -> None:
    config_id = dto["configId"]
    if await find_by_config_key(db, dto["configKey"], config_id):
        raise ApiException("参数键值已存在，请更换")
    row = (await db.execute(select(SysConfig).where(SysConfig.config_id == config_id))).scalar_one_or_none()
    if not row:
        raise ApiException("参数不存在")
    old_key = row.config_key
    row.config_name = dto["configName"]
    row.config_key = dto["configKey"]
    row.config_value = dto["configValue"]
    row.config_type = dto.get("configType") or "N"
    if dto.get("remark") is not None:
        row.remark = dto["remark"]
    row.update_by = oper
    row.update_time = utc_now()
    await db.flush()
    # 改键名时旧缓存也要删，再删新键缓存后广播（对齐 NestJS addOrUpdate）
    if old_key != dto["configKey"]:
        await redis.delete(SysKeys.config(old_key))
    await redis.delete(SysKeys.config(dto["configKey"]))
    await broadcast_config_change()


# 按 id 数组删除（全局表，无租户过滤）
async def remove(db, ids: list[int]) -> None:
    if not ids:
        return
    # 先查出 configKey 用于删缓存（对齐 NestJS delete）
    rows = (await db.execute(select(SysConfig).where(SysConfig.config_id.in_(ids)))).scalars().all()
    await db.execute(delete(SysConfig).where(SysConfig.config_id.in_(ids)))
    keys = [SysKeys.config(row.config_key) for row in rows]
    if keys:
        await redis.delete(*keys)
    await broadcast_config_change()


# 通过 configKey 懒查询参数值（先 Redis 再回源 DB 回填缓存）
async def lazy_find_by_config_key(db, config_key: str) -> str:
    cache_key = SysKeys.config(config_key)
    cached = await redis.get(cache_key)
    if cached is not None:
        return cached
    row = (await db.execute(select(SysConfig).where(SysConfig.config_key == config_key))).scalar_one_or_none()
    config_value = row.config_value if row else ""
    await redis.set(cache_key, config_value, ex=SysRedisKeyTTL.CONFIG_CACHE)
    return config_value


# 清除全部参数缓存（scan 删除 qadmin:sys:config:*，禁用 KEYS）
async def refresh_cache() -> None:
    pattern = SysKeys.config("*")
    keys_to_delete: list[str] = []
    async for key in redis.scan_iter(match=pattern, count=100):
        keys_to_delete.append(key)
    if keys_to_delete:
        await redis.delete(*keys_to_delete)
    # 清缓存即视为配置变更，广播让其他后端 L1 失效重载（对齐 NestJS/Rust refreshCache）
    await broadcast_config_change()
