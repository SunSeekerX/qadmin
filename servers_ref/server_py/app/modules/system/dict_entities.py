# 字典模块实体：列定义对齐 init.sql（sys_dict_type / sys_dict_data）
# 不建外键关系映射，dict_data 通过 dict_type_dict_id 列手动 join dict_type（对齐项目"程序关联"规则）
# 两表均无 tenant_id（全局表），继承 BaseEntity 而非 TenantBaseEntity
from typing import Optional

from sqlalchemy import Integer, String
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, BaseEntity


class DictType(Base, BaseEntity):
    __tablename__ = "sys_dict_type"
    dict_id: Mapped[int] = mapped_column("dict_id", Integer, primary_key=True, autoincrement=True)
    dict_name: Mapped[str] = mapped_column("dict_name", String(100), default="")
    dict_type: Mapped[str] = mapped_column("dict_type", String(100), default="")
    status: Mapped[str] = mapped_column("status", String(1), default="0")


class DictData(Base, BaseEntity):
    __tablename__ = "sys_dict_data"
    # 主键列名就是 dict_data（字典编码），属性名 dict_code 映射列 "dict_data"
    dict_code: Mapped[int] = mapped_column("dict_data", Integer, primary_key=True, autoincrement=True)
    dict_sort: Mapped[int] = mapped_column("dict_sort", Integer, default=0)
    dict_label: Mapped[str] = mapped_column("dict_label", String(100), default="")
    dict_value: Mapped[str] = mapped_column("dict_value", String(100), default="")
    css_class: Mapped[Optional[str]] = mapped_column("css_class", String(100), default=None)
    list_class: Mapped[Optional[str]] = mapped_column("list_class", String(100), default=None)
    is_default: Mapped[str] = mapped_column("is_default", String(1), default="N")
    status: Mapped[str] = mapped_column("status", String(1), default="0")
    # 外键列名 dict_type_dict_id（对齐 init.sql），属性名 dict_type_dict_id
    dict_type_dict_id: Mapped[Optional[int]] = mapped_column("dict_type_dict_id", Integer, default=None)
