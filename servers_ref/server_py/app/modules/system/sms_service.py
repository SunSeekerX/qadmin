# 短信服务（对齐 NestJS SmsService）；sms_channel/sms_template/sms_log 三表均全局无租户隔离
import json
import re

from sqlalchemy import delete, func, select

from app.core.response import ApiException
from app.libs import utc_now
from app.log import get_logger
from app.modules.system.sms_entities import SmsChannel, SmsLog, SmsTemplate
from app.modules.system.sms_sender import create_sms_sender

logger = get_logger("sms")


# 渲染模板内容：{param} 占位替换，缺失的参数原样保留（对齐 NestJS render）
def _render(content: str, params: dict | None) -> str:
    if not params:
        return content
    return re.sub(r"\{(\w+)\}", lambda m: str(params[m.group(1)]) if m.group(1) in params else m.group(0), content)


# ========== 渠道行转 dict（字段平铺） ==========


# 凭据出参打码：apiKey/apiSecret 命中 @Sensitive(password) 掩码（对齐 NestJS SensitiveInterceptor），有值即固定 ****** 不回吐明文
def _mask_secret(value: str | None) -> str | None:
    return "******" if value else value


# 编辑回传打码值(纯 * 串)或留空视为"不修改"，保持原值不覆盖（对齐 NestJS isMaskedOrEmpty）
def _is_masked_or_empty(value: str | None) -> bool:
    return not value or bool(re.fullmatch(r"\*+", value))


def _channel_to_dict(row: SmsChannel) -> dict:
    return {
        "id": row.id,
        "signature": row.signature,
        "code": row.code,
        "apiUrl": row.api_url,
        "apiKey": _mask_secret(row.api_key),
        "apiSecret": _mask_secret(row.api_secret),
        "status": row.status,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


def _template_to_dict(row: SmsTemplate) -> dict:
    return {
        "id": row.id,
        "code": row.code,
        "name": row.name,
        "content": row.content,
        "apiTemplateId": row.api_template_id,
        "channelId": row.channel_id,
        "status": row.status,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


def _log_to_dict(row: SmsLog) -> dict:
    return {
        "id": row.id,
        "channelId": row.channel_id,
        "templateId": row.template_id,
        "templateCode": row.template_code,
        "mobile": row.mobile,
        "content": row.content,
        "params": row.params,
        "sendStatus": row.send_status,
        "errorMsg": row.error_msg,
        "createTime": row.create_time,
    }


# ========== 发送 ==========


# 按模板编码发短信，落发送日志，返回 {success, error}（供登录验证码等业务调用）
async def send_sms(db, mobile: str, template_code: str, params: dict | None) -> dict:
    template = (
        await db.execute(select(SmsTemplate).where(SmsTemplate.code == template_code, SmsTemplate.status == "0"))
    ).scalar_one_or_none()
    if not template:
        raise ApiException("短信模板不存在或已停用")
    channel = (
        await db.execute(select(SmsChannel).where(SmsChannel.id == template.channel_id, SmsChannel.status == "0"))
    ).scalar_one_or_none()
    if not channel:
        raise ApiException("短信渠道不存在或已停用")
    content = _render(template.content, params)
    # 发送（发送器内部不抛业务异常，异常在此兜底转失败结果，打印完整堆栈）
    try:
        result = await create_sms_sender(channel.code).send(channel, mobile, content, template.api_template_id, params or {})
        success = result.success
        error = result.error
    except Exception as e:
        logger.exception("短信发送失败")
        success = False
        error = str(e)
    # 落日志（日志表只有 create_time，显式控制）
    row = SmsLog(
        channel_id=channel.id,
        template_id=template.id,
        template_code=template_code,
        mobile=mobile,
        content=content,
        params=json.dumps(params, ensure_ascii=False) if params else None,
        send_status="1" if success else "2",
        error_msg=(error or "")[:512],
        create_time=utc_now(),
    )
    db.add(row)
    await db.commit()
    return {"success": success, "error": error}


# ========== 渠道 ==========


# 新增渠道（时间显式控制）
async def add_channel(db, dto: dict, oper: str) -> None:
    now = utc_now()
    row = SmsChannel(
        signature=dto.get("signature") or "",
        code=dto["code"],
        api_url=dto.get("apiUrl") or "",
        api_key=dto.get("apiKey") or "",
        api_secret=dto.get("apiSecret") or "",
        status=dto.get("status") or "0",
        remark=dto.get("remark") or "",
        create_by=oper,
        update_by=oper,
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.commit()


# 修改渠道（update_time 显式控制）
async def update_channel(db, dto: dict, oper: str) -> None:
    row = (await db.execute(select(SmsChannel).where(SmsChannel.id == dto["id"]))).scalar_one_or_none()
    if not row:
        raise ApiException("渠道不存在")
    row.signature = dto.get("signature") or ""
    row.code = dto["code"]
    row.api_url = dto.get("apiUrl") or ""
    # 打码值/空表示前端未改凭据，保持原值不覆盖（对齐 NestJS updateChannel isMaskedOrEmpty）
    if not _is_masked_or_empty(dto.get("apiKey")):
        row.api_key = dto["apiKey"]
    if not _is_masked_or_empty(dto.get("apiSecret")):
        row.api_secret = dto["apiSecret"]
    row.status = dto.get("status") or "0"
    if dto.get("remark") is not None:
        row.remark = dto["remark"]
    row.update_by = oper
    row.update_time = utc_now()
    await db.commit()


# 按 id 数组删除渠道
async def delete_channel(db, ids: list[int]) -> None:
    if not ids:
        return
    await db.execute(delete(SmsChannel).where(SmsChannel.id.in_(ids)))
    await db.commit()


# 分页查询渠道（signature 模糊，status 精确，按 create_time 升序）
async def channel_list(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(SmsChannel)
    if query.get("signature"):
        stmt = stmt.where(SmsChannel.signature.like(f"%{query['signature']}%"))
    if query.get("status"):
        stmt = stmt.where(SmsChannel.status == query["status"])
    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()
    stmt = stmt.order_by(SmsChannel.create_time)
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    rows = (await db.execute(stmt.offset(skip).limit(page_size))).scalars().all()
    return [_channel_to_dict(row) for row in rows], total


# 启用渠道列表（模板下拉，仅 id/signature/code）
async def channel_enabled_list(db) -> list[dict]:
    rows = (
        await db.execute(
            select(SmsChannel.id, SmsChannel.signature, SmsChannel.code)
            .where(SmsChannel.status == "0")
            .order_by(SmsChannel.create_time)
        )
    ).all()
    return [{"id": r.id, "signature": r.signature, "code": r.code} for r in rows]


# 渠道详情
async def find_channel_by_id(db, channel_id: int) -> dict | None:
    row = (await db.execute(select(SmsChannel).where(SmsChannel.id == channel_id))).scalar_one_or_none()
    return _channel_to_dict(row) if row else None


# ========== 模板 ==========


# 新增模板（编码查重后插入）
async def add_template(db, dto: dict, oper: str) -> None:
    exist = (await db.execute(select(SmsTemplate).where(SmsTemplate.code == dto["code"]))).scalar_one_or_none()
    if exist:
        raise ApiException("模板编码已存在")
    now = utc_now()
    row = SmsTemplate(
        code=dto["code"],
        name=dto.get("name") or "",
        content=dto["content"],
        api_template_id=dto.get("apiTemplateId") or "",
        channel_id=dto.get("channelId") or 0,
        status=dto.get("status") or "0",
        remark=dto.get("remark") or "",
        create_by=oper,
        update_by=oper,
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.commit()


# 修改模板（update_time 显式控制）
async def update_template(db, dto: dict, oper: str) -> None:
    row = (await db.execute(select(SmsTemplate).where(SmsTemplate.id == dto["id"]))).scalar_one_or_none()
    if not row:
        raise ApiException("模板不存在")
    row.code = dto["code"]
    row.name = dto.get("name") or ""
    row.content = dto["content"]
    row.api_template_id = dto.get("apiTemplateId") or ""
    row.channel_id = dto.get("channelId") or 0
    row.status = dto.get("status") or "0"
    if dto.get("remark") is not None:
        row.remark = dto["remark"]
    row.update_by = oper
    row.update_time = utc_now()
    await db.commit()


# 按 id 数组删除模板
async def delete_template(db, ids: list[int]) -> None:
    if not ids:
        return
    await db.execute(delete(SmsTemplate).where(SmsTemplate.id.in_(ids)))
    await db.commit()


# 分页查询模板（code 模糊，status 精确，按 create_time 升序）
async def template_list(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(SmsTemplate)
    if query.get("code"):
        stmt = stmt.where(SmsTemplate.code.like(f"%{query['code']}%"))
    if query.get("status"):
        stmt = stmt.where(SmsTemplate.status == query["status"])
    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()
    stmt = stmt.order_by(SmsTemplate.create_time)
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    rows = (await db.execute(stmt.offset(skip).limit(page_size))).scalars().all()
    return [_template_to_dict(row) for row in rows], total


# 模板详情
async def find_template_by_id(db, template_id: int) -> dict | None:
    row = (await db.execute(select(SmsTemplate).where(SmsTemplate.id == template_id))).scalar_one_or_none()
    return _template_to_dict(row) if row else None


# ========== 日志 ==========


# 分页查询发送日志（mobile 模糊，sendStatus 精确，按 id 降序）
async def log_list(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(SmsLog)
    if query.get("mobile"):
        stmt = stmt.where(SmsLog.mobile.like(f"%{query['mobile']}%"))
    if query.get("sendStatus"):
        stmt = stmt.where(SmsLog.send_status == query["sendStatus"])
    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()
    stmt = stmt.order_by(SmsLog.id.desc())
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    rows = (await db.execute(stmt.offset(skip).limit(page_size))).scalars().all()
    return [_log_to_dict(row) for row in rows], total
