# 短信实体：列定义对齐 migrate_pending.sql sms_channel / sms_template / sms_log
# 三表 NestJS 实体均继承普通 BaseEntity（非 TenantBaseEntity），故全局无租户隔离
# sms_log 为日志表，按约定不继承 BaseEntity，仅有 create_time
from datetime import datetime
from typing import Optional

from sqlalchemy import Integer, String, Text
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, BaseEntity


class SmsChannel(Base, BaseEntity):
    __tablename__ = "sms_channel"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    signature: Mapped[str] = mapped_column("signature", String(64), default="")
    code: Mapped[str] = mapped_column("code", String(32))
    api_url: Mapped[str] = mapped_column("api_url", String(255), default="")
    api_key: Mapped[str] = mapped_column("api_key", String(128), default="")
    api_secret: Mapped[str] = mapped_column("api_secret", String(256), default="")
    status: Mapped[str] = mapped_column("status", String(1), default="0")


class SmsTemplate(Base, BaseEntity):
    __tablename__ = "sms_template"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    code: Mapped[str] = mapped_column("code", String(64))
    name: Mapped[str] = mapped_column("name", String(64), default="")
    content: Mapped[str] = mapped_column("content", Text)
    api_template_id: Mapped[str] = mapped_column("api_template_id", String(64), default="")
    channel_id: Mapped[int] = mapped_column("channel_id", Integer, default=0)
    status: Mapped[str] = mapped_column("status", String(1), default="0")


class SmsLog(Base):
    __tablename__ = "sms_log"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    channel_id: Mapped[int] = mapped_column("channel_id", Integer, default=0)
    template_id: Mapped[int] = mapped_column("template_id", Integer, default=0)
    template_code: Mapped[str] = mapped_column("template_code", String(64), default="")
    mobile: Mapped[str] = mapped_column("mobile", String(20), default="")
    content: Mapped[Optional[str]] = mapped_column("content", Text, default=None)
    params: Mapped[Optional[str]] = mapped_column("params", Text, default=None)
    send_status: Mapped[str] = mapped_column("send_status", String(1), default="0")
    error_msg: Mapped[str] = mapped_column("error_msg", String(512), default="")
    create_time: Mapped[datetime] = mapped_column("create_time")
