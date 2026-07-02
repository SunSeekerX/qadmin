# system 模块实体：列定义对齐 init.sql / migrate_pending.sql
# 不建外键关系映射，多对多用关联表 + 程序侧手动 join（对齐项目"程序关联"规则）
from datetime import datetime
from typing import Optional

from sqlalchemy import Column, Integer, String, Table
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, BaseEntity, TenantBaseEntity

# ========== 关联表（表名/列名对齐 init.sql：sys_ 前缀 + snake_case 列）==========
user_roles_role = Table(
    "sys_user_role", Base.metadata,
    Column("user_id", Integer, primary_key=True),
    Column("role_id", Integer, primary_key=True),
)
user_posts_post = Table(
    "sys_user_post", Base.metadata,
    Column("user_id", Integer, primary_key=True),
    Column("post_id", Integer, primary_key=True),
)
role_menus_menu = Table(
    "sys_role_menu", Base.metadata,
    Column("role_id", Integer, primary_key=True),
    Column("menu_id", Integer, primary_key=True),
)
role_depts_dept = Table(
    "sys_role_dept", Base.metadata,
    Column("role_id", Integer, primary_key=True),
    Column("dept_id", Integer, primary_key=True),
)


class User(Base, TenantBaseEntity):
    __tablename__ = "sys_user"
    user_id: Mapped[int] = mapped_column("user_id", Integer, primary_key=True, autoincrement=True)
    user_name: Mapped[str] = mapped_column("user_name", String(30))
    nick_name: Mapped[str] = mapped_column("nick_name", String(30))
    user_type: Mapped[str] = mapped_column("user_type", String(2), default="00")
    email: Mapped[Optional[str]] = mapped_column("email", String(50), default=None)
    phonenumber: Mapped[Optional[str]] = mapped_column("phonenumber", String(11), default=None)
    sex: Mapped[str] = mapped_column("sex", String(1), default="0")
    avatar: Mapped[str] = mapped_column("avatar", String(100), default="")
    password: Mapped[str] = mapped_column("password", String(100), default="")
    salt: Mapped[str] = mapped_column("salt", String(100), default="")
    status: Mapped[str] = mapped_column("status", String(1), default="0")
    del_flag: Mapped[str] = mapped_column("del_flag", String(1), default="0")
    login_ip: Mapped[str] = mapped_column("login_ip", String(128), default="")
    login_date: Mapped[Optional[datetime]] = mapped_column("login_date", default=None)
    dept_id: Mapped[Optional[int]] = mapped_column("dept_dept_id", Integer, default=None)
    allow_multi_session: Mapped[int] = mapped_column("allow_multi_session", Integer, default=0)


class Role(Base, TenantBaseEntity):
    __tablename__ = "sys_role"
    role_id: Mapped[int] = mapped_column("role_id", Integer, primary_key=True, autoincrement=True)
    role_name: Mapped[str] = mapped_column("role_name", String(30))
    role_key: Mapped[str] = mapped_column("role_key", String(100))
    role_sort: Mapped[int] = mapped_column("role_sort", Integer)
    data_scope: Mapped[str] = mapped_column("data_scope", String(1), default="1")
    menu_check_strictly: Mapped[int] = mapped_column("menu_check_strictly", Integer, default=1)
    dept_check_strictly: Mapped[int] = mapped_column("dept_check_strictly", Integer, default=1)
    status: Mapped[str] = mapped_column("status", String(1))
    del_flag: Mapped[str] = mapped_column("del_flag", String(1), default="0")


class Menu(Base, BaseEntity):
    __tablename__ = "sys_menu"
    menu_id: Mapped[int] = mapped_column("menu_id", Integer, primary_key=True, autoincrement=True)
    menu_name: Mapped[str] = mapped_column("menu_name", String(50))
    order_num: Mapped[int] = mapped_column("order_num", Integer)
    path: Mapped[str] = mapped_column("path", String(200), default="")
    component: Mapped[Optional[str]] = mapped_column("component", String(255), default=None)
    query: Mapped[Optional[str]] = mapped_column("query", String(255), default=None)
    is_frame: Mapped[int] = mapped_column("is_frame", Integer, default=1)
    menu_type: Mapped[str] = mapped_column("menu_type", String(1), default="")
    visible: Mapped[str] = mapped_column("visible", String(1), default="0")
    status: Mapped[str] = mapped_column("status", String(1), default="0")
    perms: Mapped[Optional[str]] = mapped_column("perms", String(100), default=None)
    icon: Mapped[str] = mapped_column("icon", String(100), default="#")
    mpath: Mapped[Optional[str]] = mapped_column("mpath", String(255), default="")
    parent_menu_id: Mapped[Optional[int]] = mapped_column("parent_menu_id", Integer, default=None)
    is_cache: Mapped[str] = mapped_column("is_cache", String(1), default="0")


class Dept(Base, TenantBaseEntity):
    __tablename__ = "sys_dept"
    dept_id: Mapped[int] = mapped_column("dept_id", Integer, primary_key=True, autoincrement=True)
    dept_name: Mapped[str] = mapped_column("dept_name", String(50), default="")
    order_num: Mapped[int] = mapped_column("order_num", Integer, default=0)
    leader: Mapped[Optional[str]] = mapped_column("leader", String(20), default=None)
    phone: Mapped[Optional[str]] = mapped_column("phone", String(11), default=None)
    email: Mapped[Optional[str]] = mapped_column("email", String(50), default=None)
    status: Mapped[str] = mapped_column("status", String(1), default="0")
    del_flag: Mapped[str] = mapped_column("del_flag", String(1), default="0")
    mpath: Mapped[Optional[str]] = mapped_column("mpath", String(255), default="")
    parent_dept_id: Mapped[Optional[int]] = mapped_column("parent_dept_id", Integer, default=None)


class Post(Base, TenantBaseEntity):
    __tablename__ = "sys_post"
    post_id: Mapped[int] = mapped_column("post_id", Integer, primary_key=True, autoincrement=True)
    post_code: Mapped[str] = mapped_column("post_code", String(64))
    post_name: Mapped[str] = mapped_column("post_name", String(50))
    post_sort: Mapped[int] = mapped_column("post_sort", Integer)
    status: Mapped[str] = mapped_column("status", String(1))
