# 站内信路由（对齐 NestJS NotifyController @Controller('system/notify')）：薄壳，DTO 校验 + 调 service
# 路径用绝对路径 /system/notify/*，主控挂载只补全局前缀
# 静态路径（template/list、send-test、message/*）必须声明在路径参数（template/{id}、message/{ids}）之前
from typing import Optional

from fastapi import APIRouter, Depends, Query
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user, require_perm
from app.common.oper_log import oper_log
from app.core.redis_keys import AdminKeys
from app.core.response import ok, ok_data, ok_page
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.system import notify_service
from app.modules.system import notify_dto as dtos

router = APIRouter()


# 取操作人 userName（登录时缓存在 admin:userName:token:{userId}，对齐 NestJS UserInfoPipe），作为 createBy/updateBy
async def _oper_name(user_id: int) -> str:
    name = await redis.get(AdminKeys.name(user_id))
    return name or ""


# ========== 模板管理 ==========


# 分页查询模板
@router.get("/system/notify/template/list", dependencies=[Depends(require_perm("system:notify-template:query"))])
async def template_list(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    name: Optional[str] = None,
    code: Optional[str] = None,
    status: Optional[str] = None,
):
    query = {"pageNum": pageNum, "pageSize": pageSize, "name": name, "code": code, "status": status}
    rows, total = await notify_service.template_list(db, query)
    return ok_page(rows, total)


# 按模板发送站内信（测试/手动），权限对齐 NestJS system:notify-template:edit
@router.post("/system/notify/send-test", dependencies=[Depends(require_perm("system:notify-template:edit")), Depends(oper_log("站内信发送测试", "1"))])
async def send_test(body: dtos.SendNotifyDto, db: AsyncSession = Depends(get_db)):
    await notify_service.send(db, body.templateCode, body.userId, body.params)
    await db.commit()
    return ok()


# 模板详情（对齐 templateDetail：{data: ...}）
@router.get("/system/notify/template/{template_id}", dependencies=[Depends(require_perm("system:notify-template:query"))])
async def template_detail(template_id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await notify_service.find_template_by_id(db, template_id))


# 新增模板
@router.post("/system/notify/template", dependencies=[Depends(oper_log("站内信模板", "2"))])
async def add_template(
    body: dtos.NotifyTemplateSaveDto,
    user: dict = Depends(require_perm("system:notify-template:add")),
    db: AsyncSession = Depends(get_db),
):
    await notify_service.add_template(db, body.model_dump(), await _oper_name(user["userId"]))
    await db.commit()
    return ok()


# 编辑模板
@router.put("/system/notify/template", dependencies=[Depends(oper_log("站内信模板", "3"))])
async def update_template(
    body: dtos.NotifyTemplateSaveDto,
    user: dict = Depends(require_perm("system:notify-template:edit")),
    db: AsyncSession = Depends(get_db),
):
    await notify_service.update_template(db, body.model_dump(), await _oper_name(user["userId"]))
    await db.commit()
    return ok()


# 删除模板（逗号分隔的 ids）
@router.delete("/system/notify/template/{ids}", dependencies=[Depends(require_perm("system:notify-template:remove")), Depends(oper_log("站内信模板", "4"))])
async def delete_template(ids: str, db: AsyncSession = Depends(get_db)):
    id_list = [int(x) for x in ids.split(",") if x]
    await notify_service.delete_template(db, id_list)
    await db.commit()
    return ok()


# ========== 我的消息（仅需登录，无权限串，userId 取当前用户） ==========


# 我的站内信分页
@router.get("/system/notify/message/my-list")
async def my_list(
    user: dict = Depends(get_current_user),
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    readStatus: Optional[str] = None,
):
    query = {"pageNum": pageNum, "pageSize": pageSize, "readStatus": readStatus}
    rows, total = await notify_service.my_list(db, user["userId"], query)
    return ok_page(rows, total)


# 未读数量（对齐 unreadCount：{data: n}）
@router.get("/system/notify/message/unread-count")
async def unread_count(user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    return ok_data(await notify_service.unread_count(db, user["userId"]))


# 标记已读
@router.put("/system/notify/message/read")
async def read(body: dtos.ReadDto, user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    await notify_service.mark_read(db, user["userId"], body.ids)
    await db.commit()
    return ok()


# 全部已读
@router.put("/system/notify/message/read-all")
async def read_all(user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    await notify_service.mark_all_read(db, user["userId"])
    await db.commit()
    return ok()


# 删除我的消息（逗号分隔的 ids）
@router.delete("/system/notify/message/{ids}")
async def delete_message(ids: str, user: dict = Depends(get_current_user), db: AsyncSession = Depends(get_db)):
    id_list = [int(x) for x in ids.split(",") if x]
    await notify_service.delete_message(db, user["userId"], id_list)
    await db.commit()
    return ok()
