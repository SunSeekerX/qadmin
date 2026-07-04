# 邮件模块服务（对齐 NestJS MailService）；三表均为全局表，不加 tenant_clause
# 发送走 stdlib smtplib（包在 asyncio.to_thread 避免阻塞事件循环），不引入新依赖
import asyncio
import re
import smtplib
from email.header import Header
from email.mime.text import MIMEText
from email.utils import formataddr

from sqlalchemy import delete, func, insert, select, update

from app.core.response import ApiException
from app.libs import utc_now
from app.log import get_logger
from app.modules.system.mail_entities import MailAccount, MailLog, MailTemplate

logger = get_logger("mail")


# 模板渲染：把 {param} 替换为 params[param]，缺失的占位符原样保留（对齐 NestJS render）
def render(content: str, params: dict | None) -> str:
    if not params:
        return content
    return re.sub(r"\{(\w+)\}", lambda m: str(params[m.group(1)]) if m.group(1) in params else m.group(0), content)


# 计算分页 skip/take（对齐 NestJS PaginationPipe）：take=0 表示不限制
def _skip_take(query: dict) -> tuple[int, int]:
    page_num = query.get("pageNum")
    page_size = query.get("pageSize")
    skip = (page_num - 1) * page_size if page_num and page_size else 0
    take = page_size if page_size else 0
    return skip, take


# 实际发送邮件（同步阻塞，由 send() 用 to_thread 调用）
# 返回 (success, error)；对齐 mail_sender.ts 的 MailSendResult
def _send_sync(account: MailAccount, to: str, subject: str, html: str, nickname: str) -> tuple[bool, str]:
    try:
        msg = MIMEText(html, "html", "utf-8")
        msg["Subject"] = Header(subject, "utf-8")
        # 发件人带昵称（对齐 nodemailer from `"nickname" <mail>`）
        msg["From"] = formataddr((nickname, account.mail)) if nickname else account.mail
        msg["To"] = to
        # ssl=='1' 用 SMTP_SSL，否则普通 SMTP（对齐 secure: account.ssl === '1'）
        if account.ssl == "1":
            server = smtplib.SMTP_SSL(account.host, account.port, timeout=30)
        else:
            server = smtplib.SMTP(account.host, account.port, timeout=30)
        try:
            if account.username and account.password:
                server.login(account.username, account.password)
            server.sendmail(account.mail, [to], msg.as_string())
        finally:
            server.quit()
        return True, ""
    except Exception as e:
        # 打印完整堆栈（对齐日志规则），返回失败原因
        logger.exception("邮件发送失败")
        return False, str(e)


# 按模板编码发邮件，落发送日志，返回 {success,error}（对齐 NestJS send）
async def send(db, to: str, template_code: str, params: dict | None) -> dict:
    template = (await db.execute(
        select(MailTemplate).where(MailTemplate.code == template_code, MailTemplate.status == "0")
    )).scalar_one_or_none()
    if not template:
        raise ApiException("邮件模板不存在或已停用")
    account = (await db.execute(
        select(MailAccount).where(MailAccount.id == template.account_id, MailAccount.status == "0")
    )).scalar_one_or_none()
    if not account:
        raise ApiException("邮箱账号不存在或已停用")
    title = render(template.title, params)
    content = render(template.content, params)
    # 真实发送（管理后台触发，非热路径，必须 await）
    success, error = await asyncio.to_thread(_send_sync, account, to, title, content, template.nickname)
    # 落日志（日志表仅 create_time，无 update_time）
    await db.execute(insert(MailLog).values(
        account_id=account.id,
        template_id=template.id,
        template_code=template_code,
        to_mail=to,
        title=title,
        content=content,
        send_status="1" if success else "2",
        error_msg=(error or "")[:512],
        create_time=utc_now(),
    ))
    await db.commit()
    return {"success": success, "error": error}


# ========== 账号 ==========


# 凭据出参打码：SMTP password 命中 @Sensitive(password) 掩码（对齐 NestJS SensitiveInterceptor），有值即固定 ****** 不回吐明文
def _mask_secret(value: str | None) -> str | None:
    return "******" if value else value


# 编辑回传打码值(纯 * 串)或留空视为"不修改"，保持原值不覆盖（对齐 NestJS isMaskedOrEmpty）
def _is_masked_or_empty(value: str | None) -> bool:
    return not value or bool(re.fullmatch(r"\*+", value))


def _account_to_dict(row: MailAccount) -> dict:
    return {
        "id": row.id,
        "name": row.name,
        "mail": row.mail,
        "username": row.username,
        "password": _mask_secret(row.password),
        "host": row.host,
        "port": row.port,
        "ssl": row.ssl,
        "status": row.status,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 新增账号（显式时间，对齐 addAccount）
async def add_account(db, dto: dict, oper: str) -> None:
    now = utc_now()
    await db.execute(insert(MailAccount).values(
        name=dto.get("name") or "",
        mail=dto["mail"],
        username=dto.get("username") or "",
        password=dto.get("password") or "",
        host=dto["host"],
        port=dto["port"],
        ssl=dto.get("ssl") or "1",
        status=dto.get("status") or "0",
        remark=dto.get("remark") or "",
        create_by=oper, update_by=oper, create_time=now, update_time=now,
    ))
    await db.commit()


# 修改账号（按 id 定位，仅改业务字段与 update_time，对齐 updateAccount）
async def update_account(db, dto: dict, oper: str) -> None:
    exist = (await db.execute(select(MailAccount).where(MailAccount.id == dto["id"]))).scalar_one_or_none()
    if not exist:
        raise ApiException("账号不存在")
    # 打码值/空表示前端未改密码，保持原值不覆盖（对齐 NestJS updateAccount isMaskedOrEmpty）
    password = exist.password if _is_masked_or_empty(dto.get("password")) else dto["password"]
    await db.execute(update(MailAccount).where(MailAccount.id == dto["id"]).values(
        name=dto.get("name") or "",
        mail=dto["mail"],
        username=dto.get("username") or "",
        password=password,
        host=dto["host"],
        port=dto["port"],
        ssl=dto.get("ssl") or "1",
        status=dto.get("status") or "0",
        update_by=oper, update_time=utc_now(),
    ))
    await db.commit()


# 批量删除账号（WHERE id IN (...) 一条 SQL）
async def delete_account(db, ids: list[int]) -> None:
    if not ids:
        return
    await db.execute(delete(MailAccount).where(MailAccount.id.in_(ids)))
    await db.commit()


# 分页查询账号（mail 模糊，status 精确，按 createTime 升序）
async def account_list(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(MailAccount)
    count_stmt = select(func.count()).select_from(MailAccount)
    if query.get("mail"):
        stmt = stmt.where(MailAccount.mail.like(f"%{query['mail']}%"))
        count_stmt = count_stmt.where(MailAccount.mail.like(f"%{query['mail']}%"))
    if query.get("status"):
        stmt = stmt.where(MailAccount.status == query["status"])
        count_stmt = count_stmt.where(MailAccount.status == query["status"])
    stmt = stmt.order_by(MailAccount.create_time.asc())
    skip, take = _skip_take(query)
    if take:
        stmt = stmt.offset(skip).limit(take)
    rows = (await db.execute(stmt)).scalars().all()
    total = (await db.execute(count_stmt)).scalar_one()
    return [_account_to_dict(row) for row in rows], total


# 启用账号列表（模板下拉用，仅 id/name/mail，status=0 启用，按 createTime 升序）
async def account_enabled_list(db) -> list[dict]:
    rows = (await db.execute(
        select(MailAccount.id, MailAccount.name, MailAccount.mail)
        .where(MailAccount.status == "0")
        .order_by(MailAccount.create_time.asc())
    )).all()
    return [{"id": row.id, "name": row.name, "mail": row.mail} for row in rows]


# 按 id 查询账号详情
async def find_account_by_id(db, account_id: int) -> dict | None:
    row = (await db.execute(select(MailAccount).where(MailAccount.id == account_id))).scalar_one_or_none()
    return _account_to_dict(row) if row else None


# ========== 模板 ==========


def _template_to_dict(row: MailTemplate) -> dict:
    return {
        "id": row.id,
        "code": row.code,
        "name": row.name,
        "nickname": row.nickname,
        "title": row.title,
        "content": row.content,
        "accountId": row.account_id,
        "status": row.status,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 新增模板（编码唯一校验 + 显式时间，对齐 addTemplate）
async def add_template(db, dto: dict, oper: str) -> None:
    exist = (await db.execute(select(MailTemplate).where(MailTemplate.code == dto["code"]))).scalar_one_or_none()
    if exist:
        raise ApiException("模板编码已存在")
    now = utc_now()
    await db.execute(insert(MailTemplate).values(
        code=dto["code"],
        name=dto.get("name") or "",
        nickname=dto.get("nickname") or "",
        title=dto["title"],
        content=dto["content"],
        account_id=dto.get("accountId") or 0,
        status=dto.get("status") or "0",
        remark=dto.get("remark") or "",
        create_by=oper, update_by=oper, create_time=now, update_time=now,
    ))
    await db.commit()


# 修改模板（按 id 定位，仅改业务字段与 update_time，对齐 updateTemplate）
async def update_template(db, dto: dict, oper: str) -> None:
    exist = (await db.execute(select(MailTemplate).where(MailTemplate.id == dto["id"]))).scalar_one_or_none()
    if not exist:
        raise ApiException("模板不存在")
    await db.execute(update(MailTemplate).where(MailTemplate.id == dto["id"]).values(
        code=dto["code"],
        name=dto.get("name") or "",
        nickname=dto.get("nickname") or "",
        title=dto["title"],
        content=dto["content"],
        account_id=dto.get("accountId") or 0,
        status=dto.get("status") or "0",
        update_by=oper, update_time=utc_now(),
    ))
    await db.commit()


# 批量删除模板（WHERE id IN (...) 一条 SQL）
async def delete_template(db, ids: list[int]) -> None:
    if not ids:
        return
    await db.execute(delete(MailTemplate).where(MailTemplate.id.in_(ids)))
    await db.commit()


# 分页查询模板（code 模糊，status 精确，按 createTime 升序）
async def template_list(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(MailTemplate)
    count_stmt = select(func.count()).select_from(MailTemplate)
    if query.get("code"):
        stmt = stmt.where(MailTemplate.code.like(f"%{query['code']}%"))
        count_stmt = count_stmt.where(MailTemplate.code.like(f"%{query['code']}%"))
    if query.get("status"):
        stmt = stmt.where(MailTemplate.status == query["status"])
        count_stmt = count_stmt.where(MailTemplate.status == query["status"])
    stmt = stmt.order_by(MailTemplate.create_time.asc())
    skip, take = _skip_take(query)
    if take:
        stmt = stmt.offset(skip).limit(take)
    rows = (await db.execute(stmt)).scalars().all()
    total = (await db.execute(count_stmt)).scalar_one()
    return [_template_to_dict(row) for row in rows], total


# 按 id 查询模板详情
async def find_template_by_id(db, template_id: int) -> dict | None:
    row = (await db.execute(select(MailTemplate).where(MailTemplate.id == template_id))).scalar_one_or_none()
    return _template_to_dict(row) if row else None


# ========== 日志 ==========


def _log_to_dict(row: MailLog) -> dict:
    return {
        "id": row.id,
        "accountId": row.account_id,
        "templateId": row.template_id,
        "templateCode": row.template_code,
        "toMail": row.to_mail,
        "title": row.title,
        "content": row.content,
        "sendStatus": row.send_status,
        "errorMsg": row.error_msg,
        "createTime": row.create_time,
    }


# 分页查询发送日志（toMail 模糊，sendStatus 精确，按 id 倒序）
async def log_list(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(MailLog)
    count_stmt = select(func.count()).select_from(MailLog)
    if query.get("toMail"):
        stmt = stmt.where(MailLog.to_mail.like(f"%{query['toMail']}%"))
        count_stmt = count_stmt.where(MailLog.to_mail.like(f"%{query['toMail']}%"))
    if query.get("sendStatus"):
        stmt = stmt.where(MailLog.send_status == query["sendStatus"])
        count_stmt = count_stmt.where(MailLog.send_status == query["sendStatus"])
    stmt = stmt.order_by(MailLog.id.desc())
    skip, take = _skip_take(query)
    if take:
        stmt = stmt.offset(skip).limit(take)
    rows = (await db.execute(stmt)).scalars().all()
    total = (await db.execute(count_stmt)).scalar_one()
    return [_log_to_dict(row) for row in rows], total
