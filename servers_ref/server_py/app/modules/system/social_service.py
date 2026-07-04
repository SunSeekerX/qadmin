# 社交登录服务（对齐 NestJS SocialService）
# OAuth2 通用实现：授权地址 / 授权码换 token 换用户信息 / 绑定解绑 / 客户端 CRUD
# social_client/social_user/social_user_bind 均为全局表（继承 BaseEntity，无租户隔离）
import json
import re
from urllib.parse import urlencode

import httpx
from sqlalchemy import delete, func, select

from app.core.response import ApiException
from app.libs import utc_now
from app.log import get_logger
from app.modules.system.social_entities import SocialClient, SocialUser, SocialUserBind

logger = get_logger("social")


# 凭据出参打码：clientSecret 命中 @Sensitive(password) 掩码（对齐 NestJS SensitiveInterceptor），有值即固定 ****** 不回吐明文
def _mask_secret(value: str | None) -> str | None:
    return "******" if value else value


# 编辑回传打码值(纯 * 串)或留空视为"不修改"，保持原值不覆盖（对齐 NestJS isMaskedOrEmpty）
def _is_masked_or_empty(value: str | None) -> bool:
    return not value or bool(re.fullmatch(r"\*+", value))


# 客户端行转 dict（字段平铺，对齐 NestJS 直接返回实体）
def _client_to_dict(row: SocialClient) -> dict:
    return {
        "id": row.id,
        "name": row.name,
        "type": row.type,
        "clientId": row.client_id,
        "clientSecret": _mask_secret(row.client_secret),
        "authorizeUrl": row.authorize_url,
        "tokenUrl": row.token_url,
        "userInfoUrl": row.user_info_url,
        "scope": row.scope,
        "openidField": row.openid_field,
        "nicknameField": row.nickname_field,
        "avatarField": row.avatar_field,
        "status": row.status,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 绑定行转 dict（对齐 NestJS myBinds 直接返回实体）
def _bind_to_dict(row: SocialUserBind) -> dict:
    return {
        "id": row.id,
        "userId": row.user_id,
        "clientType": row.client_type,
        "socialUserId": row.social_user_id,
        "createTime": row.create_time,
        "updateTime": row.update_time,
    }


# 取启用客户端，未配置/停用抛错（对齐 getClient）
async def _get_client(db, type_: str) -> SocialClient:
    client = (await db.execute(
        select(SocialClient).where(SocialClient.type == type_, SocialClient.status == "0")
    )).scalar_one_or_none()
    if not client:
        raise ApiException(f"社交平台[{type_}]未配置或已停用")
    return client


# 构建授权跳转地址（对齐 buildAuthorizeUrl）
async def build_authorize_url(db, type_: str, redirect_uri: str, state: str | None) -> str:
    client = await _get_client(db, type_)
    params = {
        "client_id": client.client_id,
        "redirect_uri": redirect_uri,
        "response_type": "code",
        "scope": client.scope or "",
        "state": state or "",
    }
    return f"{client.authorize_url}?{urlencode(params)}"


# 授权码换 token 再取用户信息，upsert 社交用户（标准 OAuth2 流程，httpx 异步）
async def exchange_user(db, type_: str, code: str, redirect_uri: str) -> SocialUser:
    client = await _get_client(db, type_)
    async with httpx.AsyncClient(timeout=15.0) as http:
        # 授权码换访问令牌
        token_res = await http.post(
            client.token_url,
            headers={"Content-Type": "application/x-www-form-urlencoded", "Accept": "application/json"},
            content=urlencode({
                "client_id": client.client_id,
                "client_secret": client.client_secret,
                "code": code,
                "grant_type": "authorization_code",
                "redirect_uri": redirect_uri,
            }),
        )
        token_json = _safe_json(token_res)
        access_token = token_json.get("access_token")
        if not access_token:
            raise ApiException("获取访问令牌失败")

        # 访问令牌取用户信息
        user_res = await http.get(
            client.user_info_url,
            headers={"Authorization": f"Bearer {access_token}", "Accept": "application/json"},
        )
        user_info = _safe_json(user_res)

    openid = str(user_info.get(client.openid_field, "") or "")
    if not openid:
        raise ApiException("获取社交用户标识失败")
    nickname = str(user_info.get(client.nickname_field, "") or "")
    avatar = str(user_info.get(client.avatar_field, "") or "")
    raw_info = json.dumps(user_info, ensure_ascii=False)

    social = (await db.execute(
        select(SocialUser).where(SocialUser.client_type == type_, SocialUser.openid == openid)
    )).scalar_one_or_none()
    now = utc_now()
    if social:
        social.nickname = nickname
        social.avatar = avatar
        social.raw_info = raw_info
        social.update_time = now
        await db.flush()
    else:
        social = SocialUser(
            client_type=type_, openid=openid, nickname=nickname, avatar=avatar, raw_info=raw_info,
            create_by="", update_by="", create_time=now, update_time=now,
        )
        db.add(social)
        await db.flush()
    return social


# 安全解析响应 JSON（外部系统边界，失败返回空 dict）
def _safe_json(res: httpx.Response) -> dict:
    try:
        data = res.json()
        return data if isinstance(data, dict) else {}
    except Exception:
        logger.warning("解析社交平台响应 JSON 失败")
        return {}


# 社交登录：换社交用户并解析绑定的后台用户编号，未绑定返回 None（对齐 resolveLoginUser）
async def resolve_login_user(db, type_: str, code: str, redirect_uri: str) -> int | None:
    social = await exchange_user(db, type_, code, redirect_uri)
    bind = (await db.execute(
        select(SocialUserBind).where(SocialUserBind.client_type == type_, SocialUserBind.social_user_id == social.id)
    )).scalar_one_or_none()
    return bind.user_id if bind else None


# 绑定第三方账号到当前用户（对齐 bind）
async def bind(db, user_id: int, type_: str, code: str, redirect_uri: str) -> None:
    social = await exchange_user(db, type_, code, redirect_uri)
    exist = (await db.execute(
        select(SocialUserBind).where(SocialUserBind.client_type == type_, SocialUserBind.social_user_id == social.id)
    )).scalar_one_or_none()
    if exist and exist.user_id != user_id:
        raise ApiException("该社交账号已绑定其他用户")
    if exist:
        return
    now = utc_now()
    row = SocialUserBind(
        user_id=user_id, client_type=type_, social_user_id=social.id,
        create_by="", update_by="", create_time=now, update_time=now,
    )
    db.add(row)
    await db.flush()


# 解绑（对齐 unbind）
async def unbind(db, user_id: int, type_: str) -> None:
    await db.execute(delete(SocialUserBind).where(SocialUserBind.user_id == user_id, SocialUserBind.client_type == type_))


# 我的绑定列表（对齐 myBinds）
async def my_binds(db, user_id: int) -> list[dict]:
    rows = (await db.execute(select(SocialUserBind).where(SocialUserBind.user_id == user_id))).scalars().all()
    return [_bind_to_dict(row) for row in rows]


# ========== 客户端配置 ==========


# 分页查询客户端（name 模糊，status 精确，按 createTime 升序，对齐 clientList）
async def client_list(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(SocialClient)
    if query.get("name"):
        stmt = stmt.where(SocialClient.name.like(f"%{query['name']}%"))
    if query.get("status"):
        stmt = stmt.where(SocialClient.status == query["status"])

    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()

    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    stmt = stmt.order_by(SocialClient.create_time).offset(skip).limit(page_size)
    rows = (await db.execute(stmt)).scalars().all()
    return [_client_to_dict(row) for row in rows], total


# 客户端详情（对齐 findClientById）
async def find_client_by_id(db, client_id: int) -> dict | None:
    row = (await db.execute(select(SocialClient).where(SocialClient.id == client_id))).scalar_one_or_none()
    return _client_to_dict(row) if row else None


# 新增客户端（对齐 addClient，时间显式控制）
async def add_client(db, dto: dict, oper: str) -> None:
    now = utc_now()
    row = SocialClient(
        name=dto.get("name") or "",
        type=dto["type"],
        client_id=dto.get("clientId") or "",
        client_secret=dto.get("clientSecret") or "",
        authorize_url=dto.get("authorizeUrl") or "",
        token_url=dto.get("tokenUrl") or "",
        user_info_url=dto.get("userInfoUrl") or "",
        scope=dto.get("scope") or "",
        openid_field=dto.get("openidField") or "id",
        nickname_field=dto.get("nicknameField") or "name",
        avatar_field=dto.get("avatarField") or "avatar_url",
        status=dto.get("status") or "0",
        remark=dto.get("remark") or "",
        create_by=oper, update_by=oper, create_time=now, update_time=now,
    )
    db.add(row)
    await db.flush()


# 编辑客户端（对齐 updateClient，update_time 显式控制）
async def update_client(db, dto: dict, oper: str) -> None:
    client_id = dto["id"]
    row = (await db.execute(select(SocialClient).where(SocialClient.id == client_id))).scalar_one_or_none()
    if not row:
        raise ApiException("客户端配置不存在")
    row.name = dto.get("name") or ""
    row.type = dto["type"]
    row.client_id = dto.get("clientId") or ""
    # 打码值/空表示前端未改密钥，保持原值不覆盖（对齐 NestJS updateClient isMaskedOrEmpty）
    if not _is_masked_or_empty(dto.get("clientSecret")):
        row.client_secret = dto["clientSecret"]
    row.authorize_url = dto.get("authorizeUrl") or ""
    row.token_url = dto.get("tokenUrl") or ""
    row.user_info_url = dto.get("userInfoUrl") or ""
    row.scope = dto.get("scope") or ""
    row.openid_field = dto.get("openidField") or "id"
    row.nickname_field = dto.get("nicknameField") or "name"
    row.avatar_field = dto.get("avatarField") or "avatar_url"
    row.status = dto.get("status") or "0"
    if dto.get("remark") is not None:
        row.remark = dto["remark"]
    row.update_by = oper
    row.update_time = utc_now()
    await db.flush()


# 按 id 数组删除（全局表，无租户过滤，对齐 deleteClient）
async def delete_client(db, ids: list[int]) -> None:
    if not ids:
        return
    await db.execute(delete(SocialClient).where(SocialClient.id.in_(ids)))
