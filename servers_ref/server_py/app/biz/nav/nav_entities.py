# nav 实体：列定义逐字对齐 init.sql biz_nav_category / biz_nav_website
# 全局表无 tenant_id，继承 BaseEntity（对齐 NestJS Category/Website extends BaseEntity）
# version NOT NULL 无默认，INSERT 时由代码显式置 0
from sqlalchemy import Integer, String
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, BaseEntity


# 导航分类（biz_nav_category）
class NavCategory(Base, BaseEntity):
    __tablename__ = "biz_nav_category"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    name: Mapped[str] = mapped_column("name", String(50))
    sort: Mapped[int] = mapped_column("sort", Integer, default=0)


# 导航网站（biz_nav_website）；注意列名 categoryId 是 camelCase 逐字对齐 DB
class NavWebsite(Base, BaseEntity):
    __tablename__ = "biz_nav_website"
    id: Mapped[int] = mapped_column("id", Integer, primary_key=True, autoincrement=True)
    name: Mapped[str] = mapped_column("name", String(100))
    description: Mapped[str] = mapped_column("description", String(200), default="")
    url: Mapped[str] = mapped_column("url", String(255))
    color: Mapped[str | None] = mapped_column("color", String(7), nullable=True)
    sort: Mapped[int] = mapped_column("sort", Integer, default=0)
    category_id: Mapped[int] = mapped_column("categoryId", Integer)
