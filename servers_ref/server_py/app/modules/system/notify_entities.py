# 站内信实体：列定义严格对齐 migrate_pending.sql 的 notify_template / notify_message
# 两表均继承普通 BaseEntity（无 tenant_id），全局表无租户隔离（对齐 NestJS extends BaseEntity）
from datetime import datetime
from typing import Optional

from sqlalchemy import Integer, String, Text
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, BaseEntity


# 站内信模板（发送时按 code 查找；content 支持 {key} 占位）
class NotifyTemplate(Base, BaseEntity):
    __tablename__ = "notify_template"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    name: Mapped[str] = mapped_column("name", String(64))
    code: Mapped[str] = mapped_column("code", String(64))
    nickname: Mapped[str] = mapped_column("nickname", String(64), default="")
    content: Mapped[str] = mapped_column("content", Text)
    type: Mapped[str] = mapped_column("type", String(32), default="system")
    status: Mapped[str] = mapped_column("status", String(1), default="0")


# 站内信消息（按 user_id 归属，程序关联用户；read_status 0未读 1已读）
class NotifyMessage(Base, BaseEntity):
    __tablename__ = "notify_message"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    user_id: Mapped[int] = mapped_column("user_id", Integer, default=0)
    template_id: Mapped[int] = mapped_column("template_id", Integer, default=0)
    template_code: Mapped[str] = mapped_column("template_code", String(64), default="")
    template_nickname: Mapped[str] = mapped_column("template_nickname", String(64), default="")
    template_content: Mapped[str] = mapped_column("template_content", Text)
    template_type: Mapped[str] = mapped_column("template_type", String(32), default="system")
    read_status: Mapped[str] = mapped_column("read_status", String(1), default="0")
    read_time: Mapped[Optional[datetime]] = mapped_column("read_time", default=None)
