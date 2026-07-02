# 参数设置实体：列定义对齐 init.sql config 表
# 全局表，无 tenant_id，继承 BaseEntity（对齐 NestJS SysConfig extends BaseEntity）
from sqlalchemy import Integer, String
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, BaseEntity


class SysConfig(Base, BaseEntity):
    __tablename__ = "sys_config"
    config_id: Mapped[int] = mapped_column("config_id", Integer, primary_key=True, autoincrement=True)
    config_name: Mapped[str] = mapped_column("config_name", String(100), default="")
    config_key: Mapped[str] = mapped_column("config_key", String(100), default="")
    config_value: Mapped[str] = mapped_column("config_value", String(500), default="")
    config_type: Mapped[str] = mapped_column("config_type", String(1), default="N")
