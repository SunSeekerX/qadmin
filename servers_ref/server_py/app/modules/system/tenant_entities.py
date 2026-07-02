# 租户实体：对齐 migrate_pending.sql sys_tenant / sys_tenant_package
# 租户自身不隔离（平台超管 tenant_id=0 操作），故继承 BaseEntity 而非 TenantBaseEntity
from datetime import datetime
from typing import Optional

from sqlalchemy import JSON, Integer, String
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, BaseEntity

# 系统内置租户编号（平台超管所在）
SYSTEM_TENANT_ID = 0


class Tenant(Base, BaseEntity):
    __tablename__ = "sys_tenant"
    tenant_id: Mapped[int] = mapped_column("tenant_id", Integer, primary_key=True, autoincrement=True)
    name: Mapped[str] = mapped_column("name", String(30))
    contact_name: Mapped[str] = mapped_column("contact_name", String(30), default="")
    contact_mobile: Mapped[str] = mapped_column("contact_mobile", String(30), default="")
    website: Mapped[str] = mapped_column("website", String(63), default="")
    contact_user_id: Mapped[Optional[int]] = mapped_column("contact_user_id", Integer, default=None)
    status: Mapped[str] = mapped_column("status", String(1), default="0")
    package_id: Mapped[int] = mapped_column("package_id", Integer, default=0)
    expire_time: Mapped[Optional[datetime]] = mapped_column("expire_time", default=None)
    account_count: Mapped[int] = mapped_column("account_count", Integer, default=0)
    del_flag: Mapped[str] = mapped_column("del_flag", String(1), default="0")


class TenantPackage(Base, BaseEntity):
    __tablename__ = "sys_tenant_package"
    package_id: Mapped[int] = mapped_column("package_id", Integer, primary_key=True, autoincrement=True)
    name: Mapped[str] = mapped_column("name", String(30))
    status: Mapped[str] = mapped_column("status", String(1), default="0")
    menu_ids: Mapped[list] = mapped_column("menu_ids", JSON)
    del_flag: Mapped[str] = mapped_column("del_flag", String(1), default="0")
