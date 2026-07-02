# 邮件模块路由（对齐 NestJS MailController @Controller('system/mail')）
# 路径绝对 /system/mail/...；静态段(list/enabled-list/send-test)声明在 /{id} 之前避免被吞
from fastapi import APIRouter, Depends
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user, require_perm
from app.common.oper_log import oper_log
from app.core.redis_keys import AdminKeys
from app.core.response import ok, ok_data, ok_page
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.system import mail_service
from app.modules.system.mail_dto import (
    MailAccountAddDto,
    MailAccountListDto,
    MailAccountUpdateDto,
    MailLogListDto,
    MailTemplateAddDto,
    MailTemplateListDto,
    MailTemplateUpdateDto,
    SendMailDto,
)

router = APIRouter()


# 取操作人用户名（对齐 UserInfoPipe 读 AdminKeys.name），作为 createBy/updateBy
async def _oper_name(user_id: int) -> str:
    return await redis.get(AdminKeys.name(user_id)) or ""


# ========== 账号 ==========


# 分页查询账号
@router.get("/system/mail/account/list", dependencies=[Depends(require_perm("system:mail-account:query"))])
async def account_list(query: MailAccountListDto = Depends(), db: AsyncSession = Depends(get_db)):
    rows, total = await mail_service.account_list(db, query.model_dump())
    return ok_page(rows, total)


# 启用账号列表（模板下拉，无权限串，对齐 controller 仅 @ApiOperation）
@router.get("/system/mail/account/enabled-list")
async def account_enabled_list(db: AsyncSession = Depends(get_db), user: dict = Depends(get_current_user)):
    return ok_data(await mail_service.account_enabled_list(db))


# 账号详情
@router.get("/system/mail/account/{id}", dependencies=[Depends(require_perm("system:mail-account:query"))])
async def account_detail(id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await mail_service.find_account_by_id(db, id))


# 新增账号
@router.post("/system/mail/account", dependencies=[Depends(oper_log("邮箱账号", "2"))])
async def add_account(
    body: MailAccountAddDto,
    user: dict = Depends(require_perm("system:mail-account:add")),
    db: AsyncSession = Depends(get_db),
):
    await mail_service.add_account(db, body.model_dump(), await _oper_name(user["userId"]))
    return ok()


# 编辑账号
@router.put("/system/mail/account", dependencies=[Depends(oper_log("邮箱账号", "3"))])
async def update_account(
    body: MailAccountUpdateDto,
    user: dict = Depends(require_perm("system:mail-account:edit")),
    db: AsyncSession = Depends(get_db),
):
    await mail_service.update_account(db, body.model_dump(), await _oper_name(user["userId"]))
    return ok()


# 删除账号（ids 逗号分隔）
@router.delete("/system/mail/account/{ids}", dependencies=[Depends(require_perm("system:mail-account:remove"))])
async def delete_account(ids: str, db: AsyncSession = Depends(get_db)):
    id_list = [int(x) for x in ids.split(",") if x]
    await mail_service.delete_account(db, id_list)
    return ok()


# ========== 模板 ==========


# 分页查询模板
@router.get("/system/mail/template/list", dependencies=[Depends(require_perm("system:mail-template:query"))])
async def template_list(query: MailTemplateListDto = Depends(), db: AsyncSession = Depends(get_db)):
    rows, total = await mail_service.template_list(db, query.model_dump())
    return ok_page(rows, total)


# 模板详情
@router.get("/system/mail/template/{id}", dependencies=[Depends(require_perm("system:mail-template:query"))])
async def template_detail(id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await mail_service.find_template_by_id(db, id))


# 新增模板
@router.post("/system/mail/template", dependencies=[Depends(oper_log("邮件模板", "2"))])
async def add_template(
    body: MailTemplateAddDto,
    user: dict = Depends(require_perm("system:mail-template:add")),
    db: AsyncSession = Depends(get_db),
):
    await mail_service.add_template(db, body.model_dump(), await _oper_name(user["userId"]))
    return ok()


# 编辑模板
@router.put("/system/mail/template", dependencies=[Depends(oper_log("邮件模板", "3"))])
async def update_template(
    body: MailTemplateUpdateDto,
    user: dict = Depends(require_perm("system:mail-template:edit")),
    db: AsyncSession = Depends(get_db),
):
    await mail_service.update_template(db, body.model_dump(), await _oper_name(user["userId"]))
    return ok()


# 删除模板（ids 逗号分隔）
@router.delete("/system/mail/template/{ids}", dependencies=[Depends(require_perm("system:mail-template:remove"))])
async def delete_template(ids: str, db: AsyncSession = Depends(get_db)):
    id_list = [int(x) for x in ids.split(",") if x]
    await mail_service.delete_template(db, id_list)
    return ok()


# ========== 日志 / 发送 ==========


# 分页查询发送日志
@router.get("/system/mail/log/list", dependencies=[Depends(require_perm("system:mail-log:query"))])
async def log_list(query: MailLogListDto = Depends(), db: AsyncSession = Depends(get_db)):
    rows, total = await mail_service.log_list(db, query.model_dump())
    return ok_page(rows, total)


# 发送测试邮件（权限串对齐 controller system:mail-template:edit）
@router.post("/system/mail/send-test", dependencies=[Depends(oper_log("邮件发送测试", "1"))])
async def send_test(
    body: SendMailDto,
    user: dict = Depends(require_perm("system:mail-template:edit")),
    db: AsyncSession = Depends(get_db),
):
    return ok_data(await mail_service.send(db, body.to, body.templateCode, body.params))
