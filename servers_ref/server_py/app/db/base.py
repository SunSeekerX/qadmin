# SQLAlchemy 2.0 声明式基类 + 公共字段 Mixin（对齐 NestJS BaseEntity / TenantBaseEntity）
# 只用最简单的列类型，不建外键关系映射，表间关联全部由程序代码完成（对齐项目规则）
from datetime import datetime

from sqlalchemy import Integer, String
from sqlalchemy.orm import DeclarativeBase, Mapped, mapped_column


class Base(DeclarativeBase):
    pass


# 公共字段：create_time/update_time/create_by/update_by/remark
# 时间由代码显式控制（INSERT 设两者，UPDATE 设 update_time），不依赖 DB 默认值
# 无 version 列：NestJS base_entity 已移除乐观锁 version（人工决策 2026-06-21），init.sql 无此列
class BaseEntity:
    create_time: Mapped[datetime] = mapped_column("create_time")
    update_time: Mapped[datetime] = mapped_column("update_time")
    create_by: Mapped[str] = mapped_column("create_by", String(30), default="")
    update_by: Mapped[str] = mapped_column("update_by", String(30), default="")
    remark: Mapped[str] = mapped_column("remark", String(255), default="")


# 租户隔离基类：需按租户隔离的实体(user/role/dept/post/notice)继承它，多出 tenant_id 列
class TenantBaseEntity(BaseEntity):
    tenant_id: Mapped[int] = mapped_column("tenant_id", Integer, default=0)
