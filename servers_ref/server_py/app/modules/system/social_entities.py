# 社交登录实体：列定义对齐 migrate_pending.sql social_client/social_user/social_user_bind
# 三张表 NestJS 均继承 BaseEntity（非 TenantBaseEntity），故全局表，无租户隔离
from typing import Optional

from sqlalchemy import Integer, String, Text
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, BaseEntity


# 社交登录客户端配置（通用 OAuth2，字段名可配以适配各平台）
class SocialClient(Base, BaseEntity):
    __tablename__ = "social_client"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    name: Mapped[str] = mapped_column("name", String(64), default="")
    type: Mapped[str] = mapped_column("type", String(32))
    client_id: Mapped[str] = mapped_column("client_id", String(256), default="")
    client_secret: Mapped[str] = mapped_column("client_secret", String(256), default="")
    authorize_url: Mapped[str] = mapped_column("authorize_url", String(512), default="")
    token_url: Mapped[str] = mapped_column("token_url", String(512), default="")
    user_info_url: Mapped[str] = mapped_column("user_info_url", String(512), default="")
    scope: Mapped[str] = mapped_column("scope", String(128), default="")
    openid_field: Mapped[str] = mapped_column("openid_field", String(64), default="id")
    nickname_field: Mapped[str] = mapped_column("nickname_field", String(64), default="name")
    avatar_field: Mapped[str] = mapped_column("avatar_field", String(64), default="avatar_url")
    status: Mapped[str] = mapped_column("status", String(1), default="0")


# 社交用户（第三方账号）
class SocialUser(Base, BaseEntity):
    __tablename__ = "social_user"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    client_type: Mapped[str] = mapped_column("client_type", String(32))
    openid: Mapped[str] = mapped_column("openid", String(256))
    nickname: Mapped[str] = mapped_column("nickname", String(128), default="")
    avatar: Mapped[str] = mapped_column("avatar", String(512), default="")
    raw_info: Mapped[Optional[str]] = mapped_column("raw_info", Text, default=None)


# 社交账号与后台用户绑定关系（程序关联，无外键）
class SocialUserBind(Base, BaseEntity):
    __tablename__ = "social_user_bind"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    user_id: Mapped[int] = mapped_column("user_id", Integer, default=0)
    client_type: Mapped[str] = mapped_column("client_type", String(32))
    social_user_id: Mapped[int] = mapped_column("social_user_id", Integer, default=0)
