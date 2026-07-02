# 短信路由（对齐 NestJS SmsController，@Controller('system/sms')，路径绝对 /system/sms/...）
# 静态路径段(channel/list、channel/enabled-list、template/list、log/list、send-test)
# 必须声明在 channel/{id}、template/{id} 之前，避免被路径参数吞掉
from typing import Optional

from fastapi import APIRouter, Depends, Query
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user, require_perm
from app.common.oper_log import oper_log
from app.core.redis_keys import AdminKeys
from app.core.response import ok, ok_data, ok_page
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.system import sms_service
from app.modules.system.sms_dto import SendSmsDto, SmsChannelSaveDto, SmsTemplateSaveDto

router = APIRouter()


# 取操作人 userName（登录时缓存在 admin:userName:token:{userId}，对齐 NestJS UserInfoPipe）
async def _oper_name(user: dict) -> str:
    name = await redis.get(AdminKeys.name(user["userId"]))
    return name or ""


# ========== 渠道 ==========


# 分页查询渠道
@router.get("/system/sms/channel/list", dependencies=[Depends(require_perm("system:sms-channel:query"))])
async def channel_list(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    signature: Optional[str] = None,
    status: Optional[str] = None,
):
    query = {"pageNum": pageNum, "pageSize": pageSize, "signature": signature, "status": status}
    rows, total = await sms_service.channel_list(db, query)
    return ok_page(rows, total)


# 启用渠道列表（模板下拉，仅需登录无权限串，对齐 controller 无 @RequiresPermissions）
@router.get("/system/sms/channel/enabled-list")
async def channel_enabled_list(db: AsyncSession = Depends(get_db), user: dict = Depends(get_current_user)):
    return ok_data(await sms_service.channel_enabled_list(db))


# 渠道详情
@router.get("/system/sms/channel/{id}", dependencies=[Depends(require_perm("system:sms-channel:query"))])
async def channel_detail(id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await sms_service.find_channel_by_id(db, id))


# 新增渠道
@router.post("/system/sms/channel", dependencies=[Depends(oper_log("短信渠道", "2"))])
async def add_channel(
    body: SmsChannelSaveDto,
    user: dict = Depends(require_perm("system:sms-channel:add")),
    db: AsyncSession = Depends(get_db),
):
    await sms_service.add_channel(db, body.model_dump(), await _oper_name(user))
    return ok()


# 编辑渠道
@router.put("/system/sms/channel", dependencies=[Depends(oper_log("短信渠道", "3"))])
async def update_channel(
    body: SmsChannelSaveDto,
    user: dict = Depends(require_perm("system:sms-channel:edit")),
    db: AsyncSession = Depends(get_db),
):
    await sms_service.update_channel(db, body.model_dump(), await _oper_name(user))
    return ok()


# 删除渠道（ids 逗号分隔）
@router.delete("/system/sms/channel/{ids}", dependencies=[Depends(require_perm("system:sms-channel:remove"))])
async def delete_channel(ids: str, db: AsyncSession = Depends(get_db)):
    id_list = [int(x) for x in ids.split(",") if x]
    await sms_service.delete_channel(db, id_list)
    return ok()


# ========== 模板 ==========


# 分页查询模板
@router.get("/system/sms/template/list", dependencies=[Depends(require_perm("system:sms-template:query"))])
async def template_list(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    code: Optional[str] = None,
    status: Optional[str] = None,
):
    query = {"pageNum": pageNum, "pageSize": pageSize, "code": code, "status": status}
    rows, total = await sms_service.template_list(db, query)
    return ok_page(rows, total)


# 模板详情
@router.get("/system/sms/template/{id}", dependencies=[Depends(require_perm("system:sms-template:query"))])
async def template_detail(id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await sms_service.find_template_by_id(db, id))


# 新增模板
@router.post("/system/sms/template", dependencies=[Depends(oper_log("短信模板", "2"))])
async def add_template(
    body: SmsTemplateSaveDto,
    user: dict = Depends(require_perm("system:sms-template:add")),
    db: AsyncSession = Depends(get_db),
):
    await sms_service.add_template(db, body.model_dump(), await _oper_name(user))
    return ok()


# 编辑模板
@router.put("/system/sms/template", dependencies=[Depends(oper_log("短信模板", "3"))])
async def update_template(
    body: SmsTemplateSaveDto,
    user: dict = Depends(require_perm("system:sms-template:edit")),
    db: AsyncSession = Depends(get_db),
):
    await sms_service.update_template(db, body.model_dump(), await _oper_name(user))
    return ok()


# 删除模板（ids 逗号分隔）
@router.delete("/system/sms/template/{ids}", dependencies=[Depends(require_perm("system:sms-template:remove"))])
async def delete_template(ids: str, db: AsyncSession = Depends(get_db)):
    id_list = [int(x) for x in ids.split(",") if x]
    await sms_service.delete_template(db, id_list)
    return ok()


# ========== 日志 / 发送 ==========


# 分页查询发送日志
@router.get("/system/sms/log/list", dependencies=[Depends(require_perm("system:sms-log:query"))])
async def log_list(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    mobile: Optional[str] = None,
    sendStatus: Optional[str] = None,
):
    query = {"pageNum": pageNum, "pageSize": pageSize, "mobile": mobile, "sendStatus": sendStatus}
    rows, total = await sms_service.log_list(db, query)
    return ok_page(rows, total)


# 发送测试短信（权限串对齐 controller system:sms-template:edit）
@router.post("/system/sms/send-test", dependencies=[Depends(oper_log("短信发送测试", "1"))])
async def send_test(
    body: SendSmsDto,
    user: dict = Depends(require_perm("system:sms-template:edit")),
    db: AsyncSession = Depends(get_db),
):
    result = await sms_service.send_sms(db, body.mobile, body.templateCode, body.params)
    return ok_data(result)
