# isay 随言路由（对齐 NestJS IsayController，路径相对 /isay）
# 路由声明顺序：静态 public/list 在前，路径参数 {id} 在后，避免 {id} 吞掉 public/list
# public 为公开端点（无鉴权依赖，对齐 @Public()），status 强制 0，只返回 id/content/createTime
from fastapi import APIRouter, Depends, Query
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user, repeat_submit, require_perm
from app.core.redis_keys import AdminKeys
from app.core.response import ok, ok_data
from app.db.session import get_db
from app.infra.redis import redis

from app.biz.isay import isay_service
from app.biz.isay.isay_dto import CreateIsayDto, UpdateIsayDto

router = APIRouter()


# 取当前用户名（对齐 NestJS UserInfoPipe 从缓存取 userName），作为 createBy/updateBy
# 登录时必写入 AdminKeys.name，正常鉴权流程下一定存在，信任缓存不兜底
async def _oper_name(user_id: int) -> str:
    return await redis.get(AdminKeys.name(user_id))


# 公开列表（无需登录，status 强制 0，分页，keyword 模糊 content，createTime DESC）
@router.get("/isay/public")
async def public_list(
    db: AsyncSession = Depends(get_db),
    pageNum: int | None = Query(default=None),
    pageSize: int | None = Query(default=None),
    keyword: str | None = Query(default=None),
):
    rows, total = await isay_service.public_list(db, keyword, pageNum, pageSize)
    return ok_data({"rows": rows, "total": total})


# 后台分页列表（status/keyword 过滤，createTime DESC）
@router.get("/isay/list", dependencies=[Depends(require_perm("biz:isay:query"))])
async def list_isay(
    db: AsyncSession = Depends(get_db),
    pageNum: int | None = Query(default=None),
    pageSize: int | None = Query(default=None),
    status: str | None = Query(default=None),
    keyword: str | None = Query(default=None),
):
    rows, total = await isay_service.list_isay(db, status, keyword, pageNum, pageSize)
    return ok_data({"rows": rows, "total": total})


# 新增随言（createBy/updateBy = 当前用户名）
@router.post("/isay", dependencies=[Depends(require_perm("biz:isay:add")), Depends(repeat_submit())])
async def add_isay(body: CreateIsayDto, user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    await isay_service.add(db, body.model_dump(), await _oper_name(user["userId"]))
    return ok()


# 更新随言（updateBy = 当前用户名，只改 content/status）
@router.put("/isay", dependencies=[Depends(require_perm("biz:isay:edit")), Depends(repeat_submit())])
async def update_isay(body: UpdateIsayDto, user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    await isay_service.update(db, body.model_dump(), await _oper_name(user["userId"]))
    return ok()


# 详情
@router.get("/isay/{id}", dependencies=[Depends(require_perm("biz:isay:query"))])
async def get_isay(id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await isay_service.find_by_id(db, id))


# 批量删除（ids 逗号分隔，WHERE IN 一条 SQL）
@router.delete("/isay/{ids}", dependencies=[Depends(require_perm("biz:isay:remove"))])
async def delete_isay(ids: str, db: AsyncSession = Depends(get_db)):
    id_list = [int(x) for x in ids.split(",") if x]
    await isay_service.delete_isay(db, id_list)
    return ok()
