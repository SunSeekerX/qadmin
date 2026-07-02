# 敏感词实体：列定义对齐 migrate_pending.sql sensitive_word 表
# 全局表，无 tenant_id，继承 BaseEntity（对齐 NestJS SensitiveWord extends BaseEntity，全局共享不隔离租户）
from sqlalchemy import CHAR, Integer, String
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, BaseEntity


class SensitiveWord(Base, BaseEntity):
    __tablename__ = "sensitive_word"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    word: Mapped[str] = mapped_column("word", String(64), default="")
    status: Mapped[str] = mapped_column("status", CHAR(1), default="0")
