# 字典路由：对齐 NestJS DictController（全路径 /system/dict/...，外层统一挂 /api-py 前缀）
# 静态子路径（list/optionselect/refreshCache/data/type）注册在动态参数路由之前，避免被吞
from typing import Optional

from fastapi import APIRouter, Depends, Form, Query
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user, repeat_submit, require_perm
from app.common.excel import build_xlsx, xlsx_response
from app.common.oper_log import oper_log
from app.core.redis_keys import AdminKeys
from app.core.response import ok, ok_data, ok_page
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.system import dict_service
from app.modules.system.dict_dto import (
    ReqAddDictDataDto,
    ReqAddDictTypeDto,
    ReqUpdateDictDataDto,
    ReqUpdateDictTypeDto,
)

router = APIRouter()


# 取操作人用户名（对齐 NestJS UserInfoPipe，从 Redis 缓存取）
async def _oper_name(user: dict) -> str:
    name = await redis.get(AdminKeys.name(user["userId"]))
    return name or ""


# ========== 字典类型 ==========

# 分页查询字典类型列表（日期范围走 params[beginTime]/params[endTime] 括号查询参数，对齐前端）
@router.get("/system/dict/type/list", dependencies=[Depends(require_perm("system:dict:query"))])
async def type_list(
    db: AsyncSession = Depends(get_db),
    pageNum: int = 1,
    pageSize: int = 10,
    dictName: Optional[str] = None,
    dictType: Optional[str] = None,
    status: Optional[str] = None,
    beginTime: Optional[str] = Query(None, alias="params[beginTime]"),
    endTime: Optional[str] = Query(None, alias="params[endTime]"),
):
    query = {
        "pageNum": pageNum,
        "pageSize": pageSize,
        "dictName": dictName,
        "dictType": dictType,
        "status": status,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    rows, total = await dict_service.list_dict_type(db, query)
    return ok_page(rows, total)


# 取全部字典类型（下拉选项）
@router.get("/system/dict/type/optionselect", dependencies=[Depends(require_perm("system:dict:query"))])
async def type_optionselect(db: AsyncSession = Depends(get_db)):
    return ok_data(await dict_service.list_all_dict_type(db))


# 刷新缓存（清所有 sys:dictType:* 缓存）
@router.delete("/system/dict/type/refreshCache", dependencies=[Depends(require_perm("system:dict:remove"))])
async def refresh_cache():
    await dict_service.refresh_cache()
    return ok()


# 导出字典类型为 xlsx（不分页取全量；状态 0=正常 1=停用，对齐 sys_normal_disable 语义）
# 前端 download() 走 form-urlencoded 体，过滤项用 Form 读取（与 NestJS @Body 等价；不能用 JSON Pydantic body，否则 422）
@router.post("/system/dict/type/export", dependencies=[Depends(require_perm("system:dict:export")), Depends(oper_log("字典类型", "6")), Depends(repeat_submit())])
async def type_export(
    db: AsyncSession = Depends(get_db),
    dictName: Optional[str] = Form(None),
    dictType: Optional[str] = Form(None),
    status: Optional[str] = Form(None),
    beginTime: Optional[str] = Form(None, alias="params[beginTime]"),
    endTime: Optional[str] = Form(None, alias="params[endTime]"),
):
    query = {
        "dictName": dictName, "dictType": dictType, "status": status,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    rows = await dict_service.list_type_for_export(db, query)
    excel_headers = ["字典编码", "字典名称", "字典类型", "状态"]
    data = [
        [r["dictId"], r["dictName"], r["dictType"], "正常" if r["status"] == "0" else "停用"]
        for r in rows
    ]
    return xlsx_response(build_xlsx(excel_headers, data), "dict_type.xlsx")


# 新增字典类型
@router.post("/system/dict/type", dependencies=[Depends(require_perm("system:dict:add")), Depends(oper_log("字典类型", "2")), Depends(repeat_submit())])
async def add_type(body: ReqAddDictTypeDto, user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    await dict_service.create_type(db, body.model_dump(), await _oper_name(user))
    return ok()


# 编辑字典类型
@router.put("/system/dict/type", dependencies=[Depends(require_perm("system:dict:edit")), Depends(oper_log("字典类型", "3")), Depends(repeat_submit())])
async def update_type(body: ReqUpdateDictTypeDto, user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    await dict_service.update_type(db, body.model_dump(), await _oper_name(user))
    return ok()


# 通过 id 查询字典类型
@router.get("/system/dict/type/{type_id}", dependencies=[Depends(require_perm("system:dict:query"))])
async def one_dict_type(type_id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await dict_service.get_type_by_id(db, type_id))


# 删除字典类型（逗号分隔 id）
@router.delete("/system/dict/type/{type_ids}", dependencies=[Depends(require_perm("system:dict:remove")), Depends(oper_log("字典类型", "4"))])
async def delete_dict_type(type_ids: str, db: AsyncSession = Depends(get_db)):
    ids = [int(i) for i in type_ids.split(",") if i]
    await dict_service.remove_type(db, ids)
    return ok()


# ========== 字典数据 ==========

# 分页查询字典数据列表（按 dictType 必填，dictLabel/status 可选）
@router.get("/system/dict/data/list", dependencies=[Depends(require_perm("system:dict:query"))])
async def data_list(
    dictType: str,
    db: AsyncSession = Depends(get_db),
    pageNum: int = 1,
    pageSize: int = 10,
    dictLabel: Optional[str] = None,
    status: Optional[str] = None,
):
    query = {
        "pageNum": pageNum,
        "pageSize": pageSize,
        "dictType": dictType,
        "dictLabel": dictLabel,
        "status": status,
    }
    rows, total = await dict_service.list_dict_data(db, query)
    return ok_page(rows, total)


# 按字典类型取字典数据（先查缓存再回源回填）
@router.get("/system/dict/data/type/{dict_type}", dependencies=[Depends(require_perm("system:dict:query"))])
async def data_by_dict_type(dict_type: str, db: AsyncSession = Depends(get_db)):
    return ok_data(await dict_service.get_data_by_dict_type(db, dict_type))


# 导出字典数据为 xlsx（按 dictType 取全量；状态 0=正常 1=停用）
# 对齐 NestJS：dict/data/export 无权限守卫；列与顺序对齐 DictData @Excel；前端 form-urlencoded 体走查询参数读取
@router.post("/system/dict/data/export", dependencies=[Depends(oper_log("字典数据", "6")), Depends(repeat_submit())])
async def data_export(
    db: AsyncSession = Depends(get_db),
    dictType: str = Form(...),
    dictLabel: Optional[str] = Form(None),
    status: Optional[str] = Form(None),
):
    query = {"dictType": dictType, "dictLabel": dictLabel, "status": status}
    rows = await dict_service.list_data_for_export(db, query)
    excel_headers = ["字典编码", "字典排序", "字典标签", "字典键值", "样式属性（其他样式扩展）", "表格回显样式", "状态"]
    data = [
        [r["dictCode"], r["dictSort"], r["dictLabel"], r["dictValue"], r["cssClass"], r["listClass"], "正常" if r["status"] == "0" else "停用"]
        for r in rows
    ]
    return xlsx_response(build_xlsx(excel_headers, data), "dict_data.xlsx")


# 新增字典数据
@router.post("/system/dict/data", dependencies=[Depends(require_perm("system:dict:add")), Depends(oper_log("字典数据", "2")), Depends(repeat_submit())])
async def add_dict_data(body: ReqAddDictDataDto, user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    await dict_service.create_data(db, body.model_dump(), await _oper_name(user))
    return ok()


# 编辑字典数据
@router.put("/system/dict/data", dependencies=[Depends(require_perm("system:dict:edit")), Depends(oper_log("字典数据", "3")), Depends(repeat_submit())])
async def update_dict_data(body: ReqUpdateDictDataDto, user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    await dict_service.update_data(db, body.model_dump(), await _oper_name(user))
    return ok()


# 通过 dictCode 获取字典数据
@router.get("/system/dict/data/{dict_code}", dependencies=[Depends(require_perm("system:dict:query"))])
async def one_dict_data(dict_code: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await dict_service.get_data_by_id(db, dict_code))


# 删除字典数据（逗号分隔 dictCode）
@router.delete("/system/dict/data/{dict_datas}", dependencies=[Depends(require_perm("system:dict:remove")), Depends(oper_log("字典数据", "4"))])
async def delete_dict_data(dict_datas: str, db: AsyncSession = Depends(get_db)):
    ids = [int(i) for i in dict_datas.split(",") if i]
    await dict_service.remove_data(db, ids)
    return ok()
