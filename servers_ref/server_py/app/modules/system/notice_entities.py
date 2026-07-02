# 通知公告实体：列定义对齐 init.sql notice + migrate_pending.sql 追加的 tenant_id
# notice 为租户隔离表，继承 TenantBaseEntity（多出 tenant_id 列）
from typing import Optional

from sqlalchemy import Integer, String, Text
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, TenantBaseEntity


class Notice(Base, TenantBaseEntity):
    __tablename__ = "sys_notice"
    notice_id: Mapped[int] = mapped_column("notice_id", Integer, primary_key=True, autoincrement=True)
    notice_title: Mapped[str] = mapped_column("notice_title", String(50))
    # 公告类型：1通知 2公告
    notice_type: Mapped[str] = mapped_column("notice_type", String(1))
    # 公告内容：longtext，用 Text 映射
    notice_content: Mapped[Optional[str]] = mapped_column("notice_content", Text, default=None)
    # 公告状态：0正常 1关闭
    status: Mapped[str] = mapped_column("status", String(1), default="0")
