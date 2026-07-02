# isay 实体：列定义逐字对齐 init.sql biz_isay
# biz_isay 无 version 列（对齐 NestJS BaseEntity 已移除 version），故不继承带 version 的 BaseEntity，
# 公共字段在此显式声明（id/content/status + create_time/update_time/create_by/update_by/remark）
from datetime import datetime

from sqlalchemy import Integer, String, Text
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base


# 随言（biz_isay）；全局表无租户隔离
class BizIsay(Base):
    __tablename__ = "biz_isay"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    content: Mapped[str] = mapped_column("content", Text)
    status: Mapped[str] = mapped_column("status", String(1), default="0")
    create_time: Mapped[datetime] = mapped_column("create_time")
    update_time: Mapped[datetime] = mapped_column("update_time")
    create_by: Mapped[str] = mapped_column("create_by", String(30), default="")
    update_by: Mapped[str] = mapped_column("update_by", String(30), default="")
    remark: Mapped[str] = mapped_column("remark", String(255), default="")
