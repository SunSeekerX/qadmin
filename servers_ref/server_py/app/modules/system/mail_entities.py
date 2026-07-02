# 邮件模块实体：列定义严格对齐 migrate_pending.sql 的 mail_account/mail_template/mail_log
# 三表均为全局表（NestJS MailAccount/MailTemplate extends BaseEntity 无 tenant_id；MailLog 无基类），不做租户隔离
from datetime import datetime
from typing import Optional

from sqlalchemy import Integer, String, Text
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, BaseEntity


# 邮箱账号（SMTP 发件账号），对齐 NestJS MailAccount extends BaseEntity
class MailAccount(Base, BaseEntity):
    __tablename__ = "mail_account"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    # 别名
    name: Mapped[str] = mapped_column("name", String(64), default="")
    # 发件邮箱
    mail: Mapped[str] = mapped_column("mail", String(128))
    # SMTP 用户名
    username: Mapped[str] = mapped_column("username", String(128), default="")
    # SMTP 密码
    password: Mapped[str] = mapped_column("password", String(256), default="")
    # SMTP 主机
    host: Mapped[str] = mapped_column("host", String(128), default="")
    # SMTP 端口
    port: Mapped[int] = mapped_column("port", Integer, default=465)
    # 是否 SSL（0否 1是）
    ssl: Mapped[str] = mapped_column("ssl", String(1), default="1")
    # 状态（0正常 1停用）
    status: Mapped[str] = mapped_column("status", String(1), default="0")


# 邮件模板，对齐 NestJS MailTemplate extends BaseEntity；程序关联 account_id
class MailTemplate(Base, BaseEntity):
    __tablename__ = "mail_template"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    # 模板编码
    code: Mapped[str] = mapped_column("code", String(64))
    # 模板名
    name: Mapped[str] = mapped_column("name", String(64), default="")
    # 发件人昵称
    nickname: Mapped[str] = mapped_column("nickname", String(64), default="")
    # 邮件主题（支持 {param}）
    title: Mapped[str] = mapped_column("title", String(255), default="")
    # 邮件正文 HTML（支持 {param}）
    content: Mapped[str] = mapped_column("content", Text)
    # 所属账号编号
    account_id: Mapped[int] = mapped_column("account_id", Integer, default=0)
    # 状态（0正常 1停用）
    status: Mapped[str] = mapped_column("status", String(1), default="0")


# 邮件发送日志（日志表，按约定不继承 BaseEntity，仅有 create_time，无 update_time）
class MailLog(Base):
    __tablename__ = "mail_log"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    # 账号编号
    account_id: Mapped[int] = mapped_column("account_id", Integer, default=0)
    # 模板编号
    template_id: Mapped[int] = mapped_column("template_id", Integer, default=0)
    # 模板编码
    template_code: Mapped[str] = mapped_column("template_code", String(64), default="")
    # 收件邮箱
    to_mail: Mapped[str] = mapped_column("to_mail", String(128), default="")
    # 主题
    title: Mapped[str] = mapped_column("title", String(255), default="")
    # 正文
    content: Mapped[Optional[str]] = mapped_column("content", Text, default=None)
    # 发送状态（0待发 1成功 2失败）
    send_status: Mapped[str] = mapped_column("send_status", String(1), default="0")
    # 失败原因
    error_msg: Mapped[str] = mapped_column("error_msg", String(512), default="")
    # 创建时间（日志表仅此一个时间列）
    create_time: Mapped[datetime] = mapped_column("create_time")
