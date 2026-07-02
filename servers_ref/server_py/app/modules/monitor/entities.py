# monitor 模块实体：登录日志/操作日志（日志表从简，只 create_time 类时间字段，不继承 BaseEntity）
from datetime import datetime
from typing import Optional

from sqlalchemy import Integer, String
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base


class Logininfor(Base):
    __tablename__ = "mon_logininfor"
    info_id: Mapped[int] = mapped_column("info_id", Integer, primary_key=True, autoincrement=True)
    user_name: Mapped[str] = mapped_column("user_name", String(50), default="")
    ipaddr: Mapped[str] = mapped_column("ipaddr", String(128), default="")
    login_location: Mapped[str] = mapped_column("login_location", String(255), default="")
    browser: Mapped[str] = mapped_column("browser", String(50), default="")
    os: Mapped[str] = mapped_column("os", String(50), default="")
    status: Mapped[str] = mapped_column("status", String(1), default="0")
    msg: Mapped[str] = mapped_column("msg", String(255), default="")
    login_time: Mapped[datetime] = mapped_column("login_time")


class OperLog(Base):
    __tablename__ = "mon_oper_log"
    oper_id: Mapped[int] = mapped_column("oper_id", Integer, primary_key=True, autoincrement=True)
    title: Mapped[str] = mapped_column("title", String(50), default="")
    business_type: Mapped[str] = mapped_column("business_type", String(1), default="0")
    method: Mapped[str] = mapped_column("method", String(100), default="")
    request_method: Mapped[str] = mapped_column("request_method", String(10), default="")
    operator_type: Mapped[str] = mapped_column("operator_type", String(1), default="0")
    oper_name: Mapped[str] = mapped_column("oper_name", String(50), default="")
    dept_name: Mapped[str] = mapped_column("dept_name", String(50), default="")
    oper_url: Mapped[str] = mapped_column("oper_url", String(255), default="")
    oper_ip: Mapped[str] = mapped_column("oper_ip", String(128), default="")
    oper_location: Mapped[str] = mapped_column("oper_location", String(255), default="")
    oper_param: Mapped[str] = mapped_column("oper_param", String(2000), default="")
    json_result: Mapped[str] = mapped_column("json_result", String(2000), default="")
    status: Mapped[int] = mapped_column("status", Integer, default=0)
    error_msg: Mapped[str] = mapped_column("errorMsg", String(2000), default="")
    oper_time: Mapped[datetime] = mapped_column("oper_time")
