# 代码生成实体：列定义逐字对齐 migrate_pending.sql gen_table / gen_table_column
# 两表均为全局表，无 tenant_id，继承 BaseEntity（对齐 NestJS GenTable/GenTableColumn extends BaseEntity）
from sqlalchemy import BigInteger, Integer, String
from sqlalchemy.orm import Mapped, mapped_column

from app.db.base import Base, BaseEntity


class GenTable(Base, BaseEntity):
    __tablename__ = "gen_table"
    table_id: Mapped[int] = mapped_column("table_id", BigInteger, primary_key=True, autoincrement=True)
    table_name: Mapped[str] = mapped_column("table_name", String(200), default="")
    table_comment: Mapped[str] = mapped_column("table_comment", String(500), default="")
    class_name: Mapped[str] = mapped_column("class_name", String(100), default="")
    tpl_category: Mapped[str] = mapped_column("tpl_category", String(200), default="crud")
    package_name: Mapped[str] = mapped_column("package_name", String(200), default="")
    module_name: Mapped[str] = mapped_column("module_name", String(30), default="")
    business_name: Mapped[str] = mapped_column("business_name", String(30), default="")
    function_name: Mapped[str] = mapped_column("function_name", String(50), default="")
    function_author: Mapped[str] = mapped_column("function_author", String(50), default="")
    gen_type: Mapped[str] = mapped_column("gen_type", String(1), default="0")
    gen_path: Mapped[str] = mapped_column("gen_path", String(200), default="/")
    parent_menu_id: Mapped[int | None] = mapped_column("parent_menu_id", BigInteger, nullable=True)
    tree_code: Mapped[str] = mapped_column("tree_code", String(100), default="")
    tree_parent_code: Mapped[str] = mapped_column("tree_parent_code", String(100), default="")
    tree_name: Mapped[str] = mapped_column("tree_name", String(100), default="")
    sub_table_name: Mapped[str] = mapped_column("sub_table_name", String(64), default="")
    sub_table_fk_name: Mapped[str] = mapped_column("sub_table_fk_name", String(64), default="")


class GenTableColumn(Base, BaseEntity):
    __tablename__ = "gen_table_column"
    column_id: Mapped[int] = mapped_column("column_id", BigInteger, primary_key=True, autoincrement=True)
    table_id: Mapped[int] = mapped_column("table_id", BigInteger, default=0)
    column_name: Mapped[str] = mapped_column("column_name", String(200), default="")
    column_comment: Mapped[str] = mapped_column("column_comment", String(500), default="")
    column_type: Mapped[str] = mapped_column("column_type", String(100), default="")
    # 保留 RuoYi 字段名 java_type（前端下拉值 Long/String/Date 等），生成时映射为 Python/TS 类型
    java_type: Mapped[str] = mapped_column("java_type", String(100), default="String")
    java_field: Mapped[str] = mapped_column("java_field", String(200), default="")
    is_pk: Mapped[str] = mapped_column("is_pk", String(1), default="0")
    is_increment: Mapped[str] = mapped_column("is_increment", String(1), default="0")
    is_required: Mapped[str] = mapped_column("is_required", String(1), default="0")
    is_insert: Mapped[str] = mapped_column("is_insert", String(1), default="0")
    is_edit: Mapped[str] = mapped_column("is_edit", String(1), default="0")
    is_list: Mapped[str] = mapped_column("is_list", String(1), default="0")
    is_query: Mapped[str] = mapped_column("is_query", String(1), default="0")
    query_type: Mapped[str] = mapped_column("query_type", String(200), default="EQ")
    html_type: Mapped[str] = mapped_column("html_type", String(200), default="input")
    dict_type: Mapped[str] = mapped_column("dict_type", String(200), default="")
    sort: Mapped[int] = mapped_column("sort", Integer, default=0)
