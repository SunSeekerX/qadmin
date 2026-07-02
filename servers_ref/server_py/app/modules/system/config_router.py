# 参数设置路由（对齐 NestJS SysConfigController，路径相对 /system/config）
# 静态路径 list/configKey/refreshCache 必须声明在 /{configId} 之前，避免被路径参数吞掉
from typing import Optional

from fastapi import APIRouter, Depends, Form, Query
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import repeat_submit, require_perm
from app.common.excel import build_xlsx, xlsx_response
from app.common.oper_log import oper_log
from app.core.redis_keys import AdminKeys
from app.core.response import ok, ok_data, ok_page
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.system import config_service
from app.modules.system.config_dto import ConfigSaveDto

router = APIRouter()


# 取操作人 userName（登录时缓存在 admin:userName:token:{userId}，对齐 NestJS UserInfoPipe）
async def _oper_name(user: dict) -> str:
    name = await redis.get(AdminKeys.name(user["userId"]))
    return name or ""


# 分页查询参数列表（日期范围走 params[beginTime]/params[endTime] 括号查询参数，对齐前端）
@router.get("/system/config/list", dependencies=[Depends(require_perm("system:config:query"))])
async def list_config(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    configName: Optional[str] = None,
    configKey: Optional[str] = None,
    configType: Optional[str] = None,
    beginTime: Optional[str] = Query(None, alias="params[beginTime]"),
    endTime: Optional[str] = Query(None, alias="params[endTime]"),
):
    query = {
        "pageNum": pageNum,
        "pageSize": pageSize,
        "configName": configName,
        "configKey": configKey,
        "configType": configType,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    rows, total = await config_service.list_config(db, query)
    return ok_page(rows, total)


# 通过 configKey 查询参数（缓存查询，权限串对齐 Go routes 的 system:config:query）
@router.get("/system/config/configKey/{configKey}", dependencies=[Depends(require_perm("system:config:query"))])
async def one_by_config_key(configKey: str, db: AsyncSession = Depends(get_db)):
    return ok_data(await config_service.lazy_find_by_config_key(db, configKey))


# 清除缓存（清所有 sys:sysConfig:*）
@router.delete("/system/config/refreshCache", dependencies=[Depends(require_perm("system:config:remove")), Depends(oper_log("参数设置", "9"))])
async def refresh_cache():
    await config_service.refresh_cache()
    return ok()


# 导出参数列表为 xlsx（不分页取全量；直接返回二进制，不经响应壳，对齐 NestJS StreamableFile）
# 列：参数主键/参数名称/参数键名/参数键值/系统内置（config_type Y=是 N=否）
# 前端 download() 走 form-urlencoded 体，过滤项用 Form 读取（与 NestJS @Body 等价）
@router.post("/system/config/export", dependencies=[Depends(require_perm("system:config:export")), Depends(oper_log("参数设置", "6")), Depends(repeat_submit())])
async def export(
    db: AsyncSession = Depends(get_db),
    configName: Optional[str] = Form(None),
    configKey: Optional[str] = Form(None),
    configType: Optional[str] = Form(None),
    beginTime: Optional[str] = Form(None, alias="params[beginTime]"),
    endTime: Optional[str] = Form(None, alias="params[endTime]"),
):
    query = {
        "configName": configName, "configKey": configKey, "configType": configType,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    rows = await config_service.list_for_export(db, query)
    headers = ["参数主键", "参数名称", "参数键名", "参数键值", "系统内置"]
    data = [
        [r["configId"], r["configName"], r["configKey"], r["configValue"], "是" if r["configType"] == "Y" else "否"]
        for r in rows
    ]
    return xlsx_response(build_xlsx(headers, data), "config.xlsx")


# 通过 id 查询参数
@router.get("/system/config/{configId}", dependencies=[Depends(require_perm("system:config:query"))])
async def one(configId: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await config_service.get_by_id(db, configId))


# 新增参数
@router.post("/system/config", dependencies=[Depends(oper_log("参数设置", "2")), Depends(repeat_submit())])
async def add(
    body: ConfigSaveDto,
    user: dict = Depends(require_perm("system:config:add")),
    db: AsyncSession = Depends(get_db),
):
    await config_service.create(db, body.model_dump(), await _oper_name(user))
    return ok()


# 修改参数
@router.put("/system/config", dependencies=[Depends(oper_log("参数设置", "3")), Depends(repeat_submit())])
async def update(
    body: ConfigSaveDto,
    user: dict = Depends(require_perm("system:config:edit")),
    db: AsyncSession = Depends(get_db),
):
    await config_service.update(db, body.model_dump(), await _oper_name(user))
    return ok()


# 删除参数（configIds 逗号分隔）
@router.delete("/system/config/{configIds}", dependencies=[Depends(require_perm("system:config:remove")), Depends(oper_log("参数设置", "4"))])
async def delete(configIds: str, db: AsyncSession = Depends(get_db)):
    ids = [int(x) for x in configIds.split(",") if x]
    await config_service.remove(db, ids)
    return ok()
