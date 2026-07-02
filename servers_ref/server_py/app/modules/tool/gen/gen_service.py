# 代码生成服务（对齐 NestJS GenService）
# gen_table / gen_table_column 均全局表，无 tenant 过滤
# information_schema 查询用 text() + DATABASE()；表名先正则再查库校验真实存在（防注入）
import io
import os
import re
import zipfile

from sqlalchemy import delete, func, select, text

from app.core.response import ApiException
from app.libs import utc_now
from app.modules.tool.gen import gen_templates
from app.modules.tool.gen.gen_entities import GenTable, GenTableColumn

# 标识符合法性正则：只允许字母、数字、下划线（对齐 mon_database tableNameRegex）
_IDENTIFIER_REGEX = re.compile(r"^[a-zA-Z0-9_]+$")


# 生成输出目录限定在沙箱根(codegen-output)内：gen_type=1 的 gen_path 作为沙箱内子路径解析，
# 禁止用绝对路径 / .. 逃逸沙箱（防"代码生成权限"放大成服务端任意路径写文件，对齐 NestJS resolveOutDir）
def _resolve_out_dir(row: GenTable) -> str:
    sandbox_root = os.path.realpath(os.path.join(os.getcwd(), "codegen-output"))
    if row.gen_type == "1" and row.gen_path and row.gen_path != "/":
        sub = row.gen_path.lstrip("/\\")
    else:
        sub = row.business_name or "gen"
    out_dir = os.path.realpath(os.path.join(sandbox_root, sub))
    if out_dir != sandbox_root and not out_dir.startswith(sandbox_root + os.sep):
        raise ApiException("生成路径越界，必须位于 codegen-output 沙箱目录内")
    return out_dir


# gen_table 行 -> 平铺 dict（字段 camelCase，对齐 NestJS 直接返回实体）
def _table_to_dict(row: GenTable) -> dict:
    return {
        "tableId": row.table_id,
        "tableName": row.table_name,
        "tableComment": row.table_comment,
        "className": row.class_name,
        "tplCategory": row.tpl_category,
        "packageName": row.package_name,
        "moduleName": row.module_name,
        "businessName": row.business_name,
        "functionName": row.function_name,
        "functionAuthor": row.function_author,
        "genType": row.gen_type,
        "genPath": row.gen_path,
        "parentMenuId": row.parent_menu_id,
        "treeCode": row.tree_code,
        "treeParentCode": row.tree_parent_code,
        "treeName": row.tree_name,
        "subTableName": row.sub_table_name,
        "subTableFkName": row.sub_table_fk_name,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# gen_table_column 行 -> 平铺 dict
def _column_to_dict(row: GenTableColumn) -> dict:
    return {
        "columnId": row.column_id,
        "tableId": row.table_id,
        "columnName": row.column_name,
        "columnComment": row.column_comment,
        "columnType": row.column_type,
        "javaType": row.java_type,
        "javaField": row.java_field,
        "isPk": row.is_pk,
        "isIncrement": row.is_increment,
        "isRequired": row.is_required,
        "isInsert": row.is_insert,
        "isEdit": row.is_edit,
        "isList": row.is_list,
        "isQuery": row.is_query,
        "queryType": row.query_type,
        "htmlType": row.html_type,
        "dictType": row.dict_type,
        "sort": row.sort,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 校验表名合法（先正则再查 information_schema 真实存在，防 SQL 注入）
async def _validate_db_table(db, table_name: str) -> str:
    if not _IDENTIFIER_REGEX.match(table_name or ""):
        raise ApiException("非法表名")
    sql = text(
        "SELECT TABLE_NAME FROM information_schema.TABLES "
        "WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = :name"
    )
    found = (await db.execute(sql, {"name": table_name})).scalar_one_or_none()
    if not found:
        raise ApiException("表不存在")
    return found


# ========== 已导入生成表分页 ==========
async def list_tables(db, query: dict) -> tuple[list[dict], int]:
    stmt = select(GenTable)
    if query.get("tableName"):
        stmt = stmt.where(GenTable.table_name.like(f"%{query['tableName']}%"))
    if query.get("tableComment"):
        stmt = stmt.where(GenTable.table_comment.like(f"%{query['tableComment']}%"))
    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    stmt = stmt.order_by(GenTable.table_id.desc()).offset((page_num - 1) * page_size).limit(page_size)
    rows = (await db.execute(stmt)).scalars().all()
    return [_table_to_dict(row) for row in rows], total


# ========== 数据库待导入表分页（读 information_schema，排除已导入 + gen 自身表，内存分页）==========
async def list_db_tables(db, query: dict) -> tuple[list[dict], int]:
    sql_str = (
        "SELECT table_name AS tableName, table_comment AS tableComment, create_time AS createTime "
        "FROM information_schema.tables "
        "WHERE table_schema = DATABASE() AND table_name NOT IN ('gen_table', 'gen_table_column') "
        "AND table_name NOT IN (SELECT table_name FROM gen_table)"
    )
    params: dict = {}
    if query.get("tableName"):
        sql_str += " AND table_name LIKE :tableName"
        params["tableName"] = f"%{query['tableName']}%"
    if query.get("tableComment"):
        sql_str += " AND table_comment LIKE :tableComment"
        params["tableComment"] = f"%{query['tableComment']}%"
    sql_str += " ORDER BY create_time DESC"
    all_rows = (await db.execute(text(sql_str), params)).mappings().all()
    items = [dict(r) for r in all_rows]
    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 10
    skip = (page_num - 1) * page_size
    return items[skip:skip + page_size], len(items)


# ========== 表 + 字段详情（getInfo）==========
async def get_info(db, table_id: int) -> dict:
    row = (await db.execute(select(GenTable).where(GenTable.table_id == table_id))).scalar_one_or_none()
    if not row:
        raise ApiException("生成配置不存在")
    table = _table_to_dict(row)
    columns = await _list_columns(db, table_id)
    table["columns"] = columns
    return table


# 取某 table 的列配置（按 sort 升序）
async def _list_columns(db, table_id: int) -> list[dict]:
    stmt = select(GenTableColumn).where(GenTableColumn.table_id == table_id).order_by(GenTableColumn.sort.asc())
    rows = (await db.execute(stmt)).scalars().all()
    return [_column_to_dict(row) for row in rows]


# ========== 导入表（从 DB 读结构，建 gen_table + gen_table_column）==========
async def import_tables(db, table_names: list[str]) -> None:
    for table_name in table_names:
        safe_name = await _validate_db_table(db, table_name)
        exist = (await db.execute(select(GenTable).where(GenTable.table_name == safe_name))).scalar_one_or_none()
        if exist:
            continue
        meta = (await db.execute(
            text(
                "SELECT table_comment AS tableComment FROM information_schema.tables "
                "WHERE table_schema = DATABASE() AND table_name = :name"
            ),
            {"name": safe_name},
        )).mappings().first()
        table_comment = (meta["tableComment"] if meta else "") or ""
        business_name = gen_templates.to_camel_case(gen_templates.strip_table_prefix(safe_name))
        now = utc_now()
        table = GenTable(
            table_name=safe_name,
            table_comment=table_comment,
            class_name=gen_templates.to_pascal_case(gen_templates.strip_table_prefix(safe_name)),
            business_name=business_name,
            module_name="system",
            function_name=table_comment or business_name,
            function_author="",
            tpl_category="crud",
            package_name="",
            gen_type="0",
            gen_path="/",
            tree_code="",
            tree_parent_code="",
            tree_name="",
            sub_table_name="",
            sub_table_fk_name="",
            create_by="",
            update_by="",
            create_time=now,
            update_time=now,
            remark="",
        )
        db.add(table)
        await db.flush()
        db_cols = await _read_db_columns(db, safe_name)
        for idx, db_col in enumerate(db_cols):
            db.add(_build_column(table.table_id, db_col, idx + 1))
        await db.flush()


# ========== 修改生成配置（表字段 + 各列配置）==========
async def update(db, dto: dict) -> None:
    table_id = dto["tableId"]
    row = (await db.execute(select(GenTable).where(GenTable.table_id == table_id))).scalar_one_or_none()
    if not row:
        raise ApiException("生成配置不存在")
    now = utc_now()
    # 表字段（dto 缺省字段不覆盖，对齐 NestJS 全量 update 但这里按存在性处理）
    for dto_key, attr in (
        ("tableComment", "table_comment"),
        ("className", "class_name"),
        ("functionName", "function_name"),
        ("functionAuthor", "function_author"),
        ("remark", "remark"),
        ("genType", "gen_type"),
        ("genPath", "gen_path"),
        ("moduleName", "module_name"),
        ("businessName", "business_name"),
        ("packageName", "package_name"),
        ("parentMenuId", "parent_menu_id"),
        ("tplCategory", "tpl_category"),
        ("treeCode", "tree_code"),
        ("treeName", "tree_name"),
        ("treeParentCode", "tree_parent_code"),
        ("subTableName", "sub_table_name"),
        ("subTableFkName", "sub_table_fk_name"),
    ):
        if dto.get(dto_key) is not None:
            setattr(row, attr, dto[dto_key])
    row.update_time = now
    # 列配置（按 columnId 更新）
    for col in dto.get("columns") or []:
        column_id = col.get("columnId")
        if not column_id:
            continue
        col_row = (await db.execute(
            select(GenTableColumn).where(GenTableColumn.column_id == column_id)
        )).scalar_one_or_none()
        if not col_row:
            continue
        for dto_key, attr in (
            ("columnComment", "column_comment"),
            ("javaType", "java_type"),
            ("javaField", "java_field"),
            ("isInsert", "is_insert"),
            ("isEdit", "is_edit"),
            ("isList", "is_list"),
            ("isQuery", "is_query"),
            ("isRequired", "is_required"),
            ("queryType", "query_type"),
            ("htmlType", "html_type"),
            ("dictType", "dict_type"),
            ("sort", "sort"),
        ):
            if col.get(dto_key) is not None:
                setattr(col_row, attr, col[dto_key])
        col_row.update_time = now
    await db.flush()


# ========== 删除生成配置（表 + 字段）==========
async def remove(db, table_ids: list[int]) -> None:
    if not table_ids:
        return
    await db.execute(delete(GenTable).where(GenTable.table_id.in_(table_ids)))
    await db.execute(delete(GenTableColumn).where(GenTableColumn.table_id.in_(table_ids)))


# ========== 预览：返回 { 相对路径: 源码 } ==========
async def preview(db, table_id: int) -> dict:
    table = await get_info(db, table_id)
    return gen_templates.render_all(table, table.get("columns") or [])


# ========== 生成到磁盘（对齐 NestJS genCode）：gen_type=1 写 genPath，否则写 codegen-output/<业务名>，返回 {path} ==========
async def gen_code(db, table_name: str) -> dict:
    safe_name = await _validate_db_table(db, table_name)
    row = (await db.execute(select(GenTable).where(GenTable.table_name == safe_name))).scalar_one_or_none()
    if not row:
        raise ApiException("未导入该表，请先导入")
    table = _table_to_dict(row)
    table["columns"] = await _list_columns(db, row.table_id)
    files = gen_templates.render_all(table, table["columns"])
    out_dir = _resolve_out_dir(row)
    for rel_path, content in files.items():
        full = os.path.join(out_dir, rel_path)
        os.makedirs(os.path.dirname(full), exist_ok=True)
        with open(full, "w", encoding="utf-8") as f:
            f.write(content)
    return {"path": out_dir}


# ========== 批量生成代码打包 zip（对齐 NestJS batchGenCode）：返回 zip 字节供下载 ==========
async def batch_gen_code(db, table_names: list[str]) -> bytes:
    if not table_names:
        raise ApiException("未选择要生成的表")
    rows = (await db.execute(select(GenTable).where(GenTable.table_name.in_(table_names)))).scalars().all()
    if not rows:
        raise ApiException("未导入所选表，请先导入")
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w", zipfile.ZIP_DEFLATED) as zf:
        for row in rows:
            table = _table_to_dict(row)
            table["columns"] = await _list_columns(db, row.table_id)
            files = gen_templates.render_all(table, table["columns"])
            for rel_path, content in files.items():
                zf.writestr(rel_path, content)
    return buffer.getvalue()


# ========== 同步数据库结构（新增列补入，删除列移除，已有列配置保留）==========
async def synch_db(db, table_name: str) -> None:
    safe_name = await _validate_db_table(db, table_name)
    row = (await db.execute(select(GenTable).where(GenTable.table_name == safe_name))).scalar_one_or_none()
    if not row:
        raise ApiException("未导入该表")
    db_cols = await _read_db_columns(db, safe_name)
    existing = (await db.execute(
        select(GenTableColumn).where(GenTableColumn.table_id == row.table_id)
    )).scalars().all()
    existing_names = {c.column_name for c in existing}
    db_names = {c["columnName"] for c in db_cols}
    # 新增列
    to_add = [c for c in db_cols if c["columnName"] not in existing_names]
    for idx, db_col in enumerate(to_add):
        db.add(_build_column(row.table_id, db_col, len(existing) + idx + 1))
    # 删除列
    remove_ids = [c.column_id for c in existing if c.column_name not in db_names]
    if remove_ids:
        await db.execute(delete(GenTableColumn).where(GenTableColumn.column_id.in_(remove_ids)))
    await db.flush()


# 读取某表的列结构（information_schema，表名已校验）
async def _read_db_columns(db, table_name: str) -> list[dict]:
    sql = text(
        "SELECT column_name AS columnName, column_comment AS columnComment, column_type AS columnType, "
        "is_nullable AS isNullable, column_key AS columnKey, extra AS extra "
        "FROM information_schema.columns WHERE table_schema = DATABASE() AND table_name = :name "
        "ORDER BY ordinal_position"
    )
    rows = (await db.execute(sql, {"name": table_name})).mappings().all()
    return [dict(r) for r in rows]


# DB 列 -> GenTableColumn 实例（含默认勾选/类型推断，对齐 NestJS buildColumn）
def _build_column(table_id: int, db_col: dict, sort: int) -> GenTableColumn:
    column_type = db_col.get("columnType") or ""
    column_name = db_col.get("columnName") or ""
    java_type = gen_templates.mysql_to_java_type(column_type)
    is_pk = "1" if db_col.get("columnKey") == "PRI" else "0"
    is_base = column_name in gen_templates.BASE_COLUMNS
    now = utc_now()
    return GenTableColumn(
        table_id=table_id,
        column_name=column_name,
        column_comment=db_col.get("columnComment") or "",
        column_type=column_type,
        java_type=java_type,
        java_field=gen_templates.to_camel_case(column_name),
        is_pk=is_pk,
        is_increment="1" if "auto_increment" in str(db_col.get("extra") or "") else "0",
        is_required="1" if (db_col.get("isNullable") == "NO" and is_pk != "1" and not is_base) else "0",
        is_insert="0" if is_pk == "1" else "1",
        is_edit="0" if (is_pk == "1" or is_base) else "1",
        is_list="0" if is_base else "1",
        is_query="0",
        query_type="EQ",
        html_type=gen_templates.infer_html_type(column_name, java_type, gen_templates.is_text_type(column_type)),
        dict_type="",
        sort=sort,
        create_by="",
        update_by="",
        create_time=now,
        update_time=now,
        remark="",
    )
