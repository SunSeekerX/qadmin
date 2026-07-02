# 站内信服务（对齐 NestJS NotifyService）：notify_template / notify_message 均全局表，无租户隔离
# 模板 CRUD + 我的消息（列表/未读计数/已读/删除）+ 按模板发送（供其他业务调用）
import re

from sqlalchemy import delete as sa_delete, func, insert, select, update as sa_update

from app.core import app_events
from app.core.response import ApiException
from app.libs import utc_now
from app.modules.system.notify_entities import NotifyMessage, NotifyTemplate

# {key} 占位正则（对齐 NestJS /\{(\w+)\}/g）
_PLACEHOLDER = re.compile(r"\{(\w+)\}")


# 纯函数：模板渲染，{key} 替换为 params[key]，缺失保留占位
def render(content: str, params: dict | None) -> str:
    if not params:
        return content

    def _repl(match: re.Match) -> str:
        key = match.group(1)
        return str(params[key]) if key in params and params[key] is not None else "{" + key + "}"

    return _PLACEHOLDER.sub(_repl, content)


# 模板行转 dict（字段平铺，对齐 NestJS 直接返回实体）
def _template_to_dict(row: NotifyTemplate) -> dict:
    return {
        "id": row.id,
        "name": row.name,
        "code": row.code,
        "nickname": row.nickname,
        "content": row.content,
        "type": row.type,
        "status": row.status,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 消息行转 dict（字段平铺）
def _message_to_dict(row: NotifyMessage) -> dict:
    return {
        "id": row.id,
        "userId": row.user_id,
        "templateId": row.template_id,
        "templateCode": row.template_code,
        "templateNickname": row.template_nickname,
        "templateContent": row.template_content,
        "templateType": row.template_type,
        "readStatus": row.read_status,
        "readTime": row.read_time,
        "createTime": row.create_time,
        "updateTime": row.update_time,
    }


# ========== 发送（供其他业务调用） ==========


# 按模板编码向单个用户发站内信（对齐 send）
async def send(db, code: str, user_id: int, params: dict | None = None) -> None:
    template = (
        await db.execute(select(NotifyTemplate).where(NotifyTemplate.code == code, NotifyTemplate.status == "0"))
    ).scalar_one_or_none()
    if not template:
        raise ApiException(f"通知模板[{code}]不存在或已停用")
    now = utc_now()
    content = render(template.content, params)
    await db.execute(
        insert(NotifyMessage).values(
            user_id=user_id,
            template_id=template.id,
            template_code=code,
            template_nickname=template.nickname,
            template_content=content,
            template_type=template.type,
            read_status="0",
            create_time=now,
            update_time=now,
        )
    )
    # 实时推送：未启用 WebSocket 时无人订阅，自然 no-op（对齐 NestJS appEvents.emit('notify')）
    app_events.emit("notify", {"userId": user_id, "content": content})


# 批量向多个用户发同一模板（对齐 sendBatch，批量 INSERT 一条 SQL）
async def send_batch(db, code: str, user_id_arr: list[int], params: dict | None = None) -> None:
    template = (
        await db.execute(select(NotifyTemplate).where(NotifyTemplate.code == code, NotifyTemplate.status == "0"))
    ).scalar_one_or_none()
    if not template:
        raise ApiException(f"通知模板[{code}]不存在或已停用")
    if not user_id_arr:
        return
    content = render(template.content, params)
    now = utc_now()
    rows = [
        {
            "user_id": user_id,
            "template_id": template.id,
            "template_code": code,
            "template_nickname": template.nickname,
            "template_content": content,
            "template_type": template.type,
            "read_status": "0",
            "create_time": now,
            "update_time": now,
        }
        for user_id in user_id_arr
    ]
    await db.execute(insert(NotifyMessage), rows)
    # 实时推送：未启用 WebSocket 时无人订阅，自然 no-op（对齐 NestJS appEvents.emit('notify')）
    for user_id in user_id_arr:
        app_events.emit("notify", {"userId": user_id, "content": content})


# ========== 我的消息 ==========


# 我的站内信分页（对齐 myList：userId 过滤，readStatus 可选，按 id DESC）
async def my_list(db, user_id: int, query: dict) -> tuple[list[dict], int]:
    conds = [NotifyMessage.user_id == user_id]
    if query.get("readStatus"):
        conds.append(NotifyMessage.read_status == query["readStatus"])

    total_stmt = select(func.count()).select_from(NotifyMessage)
    list_stmt = select(NotifyMessage).order_by(NotifyMessage.id.desc())
    for cond in conds:
        total_stmt = total_stmt.where(cond)
        list_stmt = list_stmt.where(cond)

    # 分页（对齐 PaginationPipe：page_size 缺省不 limit 返回全部）
    page_num = query.get("pageNum")
    page_size = query.get("pageSize")
    if page_size:
        skip = (page_num - 1) * page_size if page_num else 0
        list_stmt = list_stmt.offset(skip).limit(page_size)

    total = (await db.execute(total_stmt)).scalar_one()
    rows = (await db.execute(list_stmt)).scalars().all()
    return [_message_to_dict(row) for row in rows], total


# 未读数量（对齐 unreadCount）
async def unread_count(db, user_id: int) -> int:
    return (
        await db.execute(
            select(func.count())
            .select_from(NotifyMessage)
            .where(NotifyMessage.user_id == user_id, NotifyMessage.read_status == "0")
        )
    ).scalar_one()


# 标记已读（仅本人未读消息，对齐 markRead）
async def mark_read(db, user_id: int, ids: list[int]) -> None:
    if not ids:
        return
    now = utc_now()
    await db.execute(
        sa_update(NotifyMessage)
        .where(NotifyMessage.id.in_(ids), NotifyMessage.user_id == user_id, NotifyMessage.read_status == "0")
        .values(read_status="1", read_time=now, update_time=now)
    )


# 全部已读（仅本人未读消息，对齐 markAllRead）
async def mark_all_read(db, user_id: int) -> None:
    now = utc_now()
    await db.execute(
        sa_update(NotifyMessage)
        .where(NotifyMessage.user_id == user_id, NotifyMessage.read_status == "0")
        .values(read_status="1", read_time=now, update_time=now)
    )


# 删除本人消息（防跨用户删，对齐 deleteMessage）
async def delete_message(db, user_id: int, ids: list[int]) -> None:
    if not ids:
        return
    await db.execute(sa_delete(NotifyMessage).where(NotifyMessage.id.in_(ids), NotifyMessage.user_id == user_id))


# ========== 模板管理 ==========


# 模板分页查询（对齐 templateList：name/code 模糊，status 精确，按 createTime ASC）
async def template_list(db, query: dict) -> tuple[list[dict], int]:
    conds = []
    if query.get("name"):
        conds.append(NotifyTemplate.name.like(f"%{query['name']}%"))
    if query.get("code"):
        conds.append(NotifyTemplate.code.like(f"%{query['code']}%"))
    if query.get("status"):
        conds.append(NotifyTemplate.status == query["status"])

    total_stmt = select(func.count()).select_from(NotifyTemplate)
    list_stmt = select(NotifyTemplate).order_by(NotifyTemplate.create_time.asc())
    for cond in conds:
        total_stmt = total_stmt.where(cond)
        list_stmt = list_stmt.where(cond)

    page_num = query.get("pageNum")
    page_size = query.get("pageSize")
    if page_size:
        skip = (page_num - 1) * page_size if page_num else 0
        list_stmt = list_stmt.offset(skip).limit(page_size)

    total = (await db.execute(total_stmt)).scalar_one()
    rows = (await db.execute(list_stmt)).scalars().all()
    return [_template_to_dict(row) for row in rows], total


# 按 id 查询模板（对齐 findTemplateById）
async def find_template_by_id(db, template_id: int) -> dict | None:
    row = (await db.execute(select(NotifyTemplate).where(NotifyTemplate.id == template_id))).scalar_one_or_none()
    return _template_to_dict(row) if row else None


# 新增模板（code 查重后插入，时间显式控制，对齐 addTemplate）
async def add_template(db, dto: dict, oper: str) -> None:
    exist = (
        await db.execute(select(NotifyTemplate).where(NotifyTemplate.code == dto["code"]))
    ).scalar_one_or_none()
    if exist:
        raise ApiException("模板编码已存在")
    now = utc_now()
    await db.execute(
        insert(NotifyTemplate).values(
            name=dto["name"],
            code=dto["code"],
            nickname=dto.get("nickname") or "",
            content=dto["content"],
            type=dto.get("type") or "system",
            status=dto.get("status") or "0",
            remark=dto.get("remark") or "",
            create_by=oper,
            update_by=oper,
            create_time=now,
            update_time=now,
        )
    )


# 修改模板（先校验存在，再更新，update_time 显式控制，对齐 updateTemplate）
async def update_template(db, dto: dict, oper: str) -> None:
    template_id = dto["id"]
    exist = (
        await db.execute(select(NotifyTemplate).where(NotifyTemplate.id == template_id))
    ).scalar_one_or_none()
    if not exist:
        raise ApiException("模板不存在")
    await db.execute(
        sa_update(NotifyTemplate)
        .where(NotifyTemplate.id == template_id)
        .values(
            name=dto["name"],
            code=dto["code"],
            nickname=dto.get("nickname") or "",
            content=dto["content"],
            type=dto.get("type") or "system",
            status=dto.get("status") or "0",
            update_by=oper,
            update_time=utc_now(),
        )
    )


# 删除模板（WHERE id IN 一条 SQL，对齐 deleteTemplate）
async def delete_template(db, ids: list[int]) -> None:
    if not ids:
        return
    await db.execute(sa_delete(NotifyTemplate).where(NotifyTemplate.id.in_(ids)))
