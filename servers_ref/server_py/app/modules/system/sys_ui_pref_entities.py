# 后台用户界面偏好实体：列定义对齐 migrate_pending.sql sys_ui_pref 表
# 单表存登录用户分页偏好，pagination 是 text JSON（{位置key: pageSize}），按 user_id 唯一
from sqlalchemy import Integer, String, Text
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, BaseEntity


class SysUiPref(Base, BaseEntity):
    __tablename__ = "sys_ui_pref"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    user_id: Mapped[int] = mapped_column("user_id", Integer)
    pagination: Mapped[str | None] = mapped_column("pagination", Text, default=None)
