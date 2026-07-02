# 通知公告路由（对齐 NestJS NoticeController）：薄壳，DTO 校验 + 调 service
# 路径相对 /system/notice，统一挂到 /api-py 前缀
from fastapi import APIRouter, Depends, Query
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user, repeat_submit, require_perm
from app.common.oper_log import oper_log
from app.core.redis_keys import AdminKeys
from app.core.response import ok, ok_data, ok_page
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.system import notice_service
from app.modules.system.notice_dto import NoticeCreateDto, NoticeUpdateDto

router = APIRouter()


# 取当前用户名（对齐 NestJS UserInfoPipe 从缓存取 userName），作为 createBy/updateBy
# 登录时必写入 AdminKeys.name，正常鉴权流程下一定存在，信任缓存不兜底
async def _oper_name(user_id: int) -> str:
    return await redis.get(AdminKeys.name(user_id))


# 分页查询公告
@router.get("/list", dependencies=[Depends(require_perm("system:notice:query"))])
async def list_notice(
    pageNum: int | None = Query(default=None),
    pageSize: int | None = Query(default=None),
    noticeTitle: str | None = Query(default=None),
    noticeType: str | None = Query(default=None),
    createBy: str | None = Query(default=None),
    db: AsyncSession = Depends(get_db),
):
    query = {
        "pageNum": pageNum,
        "pageSize": pageSize,
        "noticeTitle": noticeTitle,
        "noticeType": noticeType,
        "createBy": createBy,
    }
    rows, total = await notice_service.list_notice(db, query)
    return ok_page(rows, total)


# 通过 id 查询公告
@router.get("/{notice_id}", dependencies=[Depends(require_perm("system:notice:query"))])
async def get_notice(notice_id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await notice_service.get_by_id(db, notice_id))


# 新增公告
@router.post("", dependencies=[Depends(require_perm("system:notice:add")), Depends(oper_log("通知公告", "2")), Depends(repeat_submit())])
async def add_notice(
    body: NoticeCreateDto,
    user: dict = Depends(get_current_user),
    db: AsyncSession = Depends(get_db),
):
    await notice_service.create(db, body.model_dump(), await _oper_name(user["userId"]))
    await db.commit()
    return ok()


# 更新公告
@router.put("", dependencies=[Depends(require_perm("system:notice:edit")), Depends(oper_log("通知公告", "3")), Depends(repeat_submit())])
async def update_notice(
    body: NoticeUpdateDto,
    user: dict = Depends(get_current_user),
    db: AsyncSession = Depends(get_db),
):
    await notice_service.update(db, body.model_dump(), await _oper_name(user["userId"]))
    await db.commit()
    return ok()


# 删除公告（逗号分隔的 noticeIds）
@router.delete("/{notice_ids}", dependencies=[Depends(require_perm("system:notice:remove")), Depends(oper_log("通知公告", "4"))])
async def delete_notice(notice_ids: str, db: AsyncSession = Depends(get_db)):
    ids = [int(x) for x in notice_ids.split(",") if x]
    await notice_service.remove(db, ids)
    await db.commit()
    return ok()
