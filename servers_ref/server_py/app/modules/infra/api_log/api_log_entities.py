# API 日志实体：访问日志 api_access_log + 错误日志 api_error_log
# 日志表（按约定不继承 BaseEntity），列名照 migrate_pending.sql；只有 create_time 一个时间字段
# 全局表（NestJS 实体未继承 TenantBaseEntity，无 tenant_id），不做租户隔离
from datetime import datetime

from sqlalchemy import Integer, String, Text
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base


class ApiAccessLog(Base):
    __tablename__ = "api_access_log"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    user_id: Mapped[int] = mapped_column("user_id", Integer, default=0)
    request_method: Mapped[str] = mapped_column("request_method", String(16), default="")
    request_url: Mapped[str] = mapped_column("request_url", String(255), default="")
    request_params: Mapped[str | None] = mapped_column("request_params", Text, nullable=True)
    user_ip: Mapped[str] = mapped_column("user_ip", String(50), default="")
    user_agent: Mapped[str] = mapped_column("user_agent", String(512), default="")
    status: Mapped[int] = mapped_column("status", Integer, default=0)
    result_code: Mapped[int] = mapped_column("result_code", Integer, default=0)
    result_msg: Mapped[str] = mapped_column("result_msg", String(512), default="")
    duration: Mapped[int] = mapped_column("duration", Integer, default=0)
    create_time: Mapped[datetime] = mapped_column("create_time")


class ApiErrorLog(Base):
    __tablename__ = "api_error_log"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    user_id: Mapped[int] = mapped_column("user_id", Integer, default=0)
    request_method: Mapped[str] = mapped_column("request_method", String(16), default="")
    request_url: Mapped[str] = mapped_column("request_url", String(255), default="")
    request_params: Mapped[str | None] = mapped_column("request_params", Text, nullable=True)
    user_ip: Mapped[str] = mapped_column("user_ip", String(50), default="")
    user_agent: Mapped[str] = mapped_column("user_agent", String(512), default="")
    exception_name: Mapped[str] = mapped_column("exception_name", String(255), default="")
    exception_message: Mapped[str | None] = mapped_column("exception_message", Text, nullable=True)
    exception_stack_trace: Mapped[str | None] = mapped_column("exception_stack_trace", Text, nullable=True)
    # 处理状态（0未处理 1已处理 2已忽略）
    process_status: Mapped[str] = mapped_column("process_status", String(1), default="0")
    create_time: Mapped[datetime] = mapped_column("create_time")
