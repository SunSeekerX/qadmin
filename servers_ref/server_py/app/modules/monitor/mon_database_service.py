# 数据库监控服务（Go/Rust 独有域，对齐 server_go database_service.go / server_rust mon_database_service.rs）
# 只读 information_schema + SHOW CREATE TABLE + 分页查表数据；表名/列名必须先在 information_schema 校验真实存在再用反引号拼接（防注入）
import re

from sqlalchemy import text

from app.core.response import ApiException

# 标识符合法性正则：只允许字母、数字、下划线（对齐 Go tableNameRegex）
_IDENTIFIER_REGEX = re.compile(r"^[a-zA-Z0-9_]+$")


# 校验表名真实存在（先正则再查 information_schema，防 SQL 注入）
async def _validate_table_name(db, table_name: str) -> str:
    if not _IDENTIFIER_REGEX.match(table_name or ""):
        raise ApiException("非法表名")
    sql = text(
        "SELECT TABLE_NAME FROM information_schema.TABLES "
        "WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = :name"
    )
    safe_name = (await db.execute(sql, {"name": table_name})).scalar_one_or_none()
    if not safe_name:
        raise ApiException("表不存在")
    return safe_name


# 校验列名真实存在于表中（先正则再查 information_schema，防 SQL 注入）
async def _validate_column_name(db, table_name: str, column_name: str) -> str:
    if not _IDENTIFIER_REGEX.match(column_name or ""):
        raise ApiException("非法列名")
    sql = text(
        "SELECT COLUMN_NAME FROM information_schema.COLUMNS "
        "WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = :table AND COLUMN_NAME = :col"
    )
    safe_name = (await db.execute(sql, {"table": table_name, "col": column_name})).scalar_one_or_none()
    if not safe_name:
        raise ApiException("列不存在")
    return safe_name


# 获取主键列（用于分页稳定排序兜底）
async def _get_primary_key_columns(db, table_name: str) -> list[str]:
    sql = text(
        "SELECT COLUMN_NAME FROM information_schema.KEY_COLUMN_USAGE "
        "WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = :table AND CONSTRAINT_NAME = 'PRIMARY' "
        "ORDER BY ORDINAL_POSITION"
    )
    rows = (await db.execute(sql, {"table": table_name})).scalars().all()
    return list(rows)


# ========== ListTables ==========


# 查所有表信息（AUTO_INCREMENT/DATA_LENGTH/INDEX_LENGTH 转字符串，对齐 NestJS/Go 口径）
async def list_tables(db) -> list[dict]:
    sql = text(
        """
        SELECT
            TABLE_NAME as tableName,
            AUTO_INCREMENT as autoIncrement,
            UPDATE_TIME as updateTime,
            DATA_LENGTH as dataLength,
            INDEX_LENGTH as indexLength,
            ENGINE as engine,
            TABLE_ROWS as tableRows,
            TABLE_COMMENT as tableComment,
            CREATE_TIME as createTime
        FROM information_schema.TABLES
        WHERE TABLE_SCHEMA = DATABASE()
        ORDER BY TABLE_NAME
        """
    )
    rows = (await db.execute(sql)).mappings().all()
    tables = []
    for row in rows:
        auto_increment = row["autoIncrement"]
        tables.append(
            {
                "tableName": row["tableName"],
                "autoIncrement": str(auto_increment) if auto_increment is not None else None,
                "updateTime": _to_str_or_none(row["updateTime"]),
                "dataLength": str(row["dataLength"]) if row["dataLength"] is not None else "0",
                "indexLength": str(row["indexLength"]) if row["indexLength"] is not None else "0",
                "engine": row["engine"] or "",
                "tableRows": int(row["tableRows"]) if row["tableRows"] is not None else 0,
                "tableComment": row["tableComment"] or "",
                "createTime": _to_str_or_none(row["createTime"]) or "",
            }
        )
    return tables


# 时间/值转字符串（datetime 走 isoformat，None 保持 None）
def _to_str_or_none(value):
    if value is None:
        return None
    return str(value)


# ========== GetColumns ==========


# 查表列信息（先校验表名存在）
async def get_columns(db, table_name: str) -> list[dict]:
    safe = await _validate_table_name(db, table_name)
    sql = text(
        """
        SELECT
            COLUMN_NAME as columnName,
            COLUMN_TYPE as columnType,
            IS_NULLABLE as isNullable,
            COLUMN_DEFAULT as columnDefault,
            COLUMN_COMMENT as columnComment,
            COLUMN_KEY as columnKey,
            EXTRA as extra,
            ORDINAL_POSITION as ordinalPosition
        FROM information_schema.COLUMNS
        WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = :table
        ORDER BY ORDINAL_POSITION
        """
    )
    rows = (await db.execute(sql, {"table": safe})).mappings().all()
    return [
        {
            "columnName": row["columnName"] or "",
            "columnType": row["columnType"] or "",
            "isNullable": row["isNullable"] or "",
            "columnDefault": row["columnDefault"],
            "columnComment": row["columnComment"] or "",
            "columnKey": row["columnKey"] or "",
            "extra": row["extra"] or "",
            "ordinalPosition": int(row["ordinalPosition"]) if row["ordinalPosition"] is not None else 0,
        }
        for row in rows
    ]


# ========== GetIndexes ==========


# 查表索引（SHOW INDEX，先校验表名存在再反引号拼接；Cardinality 转字符串对齐 NestJS）
async def get_indexes(db, table_name: str) -> list[dict]:
    safe = await _validate_table_name(db, table_name)
    rows = (await db.execute(text(f"SHOW INDEX FROM `{safe}`"))).mappings().all()
    indexes = []
    for row in rows:
        index = dict(row)
        if "Cardinality" in index and index["Cardinality"] is not None:
            index["Cardinality"] = str(index["Cardinality"])
        indexes.append(index)
    return indexes


# ========== GetTableData ==========


# 分页查表数据（filterColumn/filterValue 过滤 + orderByColumn 排序，列名均校验存在；主键列兜底稳定排序）
async def get_table_data(db, table_name: str, query: dict) -> dict:
    safe = await _validate_table_name(db, table_name)

    page_num = query.get("pageNum") or 1
    page_size = query.get("pageSize") or 100
    if page_num < 1:
        page_num = 1
    if page_size < 1 or page_size > 1000:
        page_size = 100

    # WHERE 子句（参数化）
    where_clause = ""
    params: dict = {}
    filter_column = query.get("filterColumn")
    filter_value = query.get("filterValue")
    if filter_column and filter_value:
        safe_col = await _validate_column_name(db, safe, filter_column)
        if query.get("filterMode") == "exact":
            where_clause = f"WHERE `{safe_col}` = :filterValue"
            params["filterValue"] = filter_value
        else:
            where_clause = f"WHERE `{safe_col}` LIKE :filterValue"
            params["filterValue"] = f"%{filter_value}%"

    # COUNT
    count_sql = text(f"SELECT COUNT(*) FROM `{safe}` {where_clause}")
    total = (await db.execute(count_sql, params)).scalar_one()

    # ORDER BY（指定列时 isAsc=='ascending' 为升序否则降序，追加主键列保证分页稳定；未指定则按主键升序）
    pk_cols = await _get_primary_key_columns(db, safe)
    order_clause = ""
    order_by_column = query.get("orderByColumn")
    if order_by_column:
        safe_order_col = await _validate_column_name(db, safe, order_by_column)
        direction = "ASC" if query.get("isAsc") == "ascending" else "DESC"
        parts = [f"`{safe_order_col}` {direction}"]
        for pk in pk_cols:
            if pk != safe_order_col:
                parts.append(f"`{pk}` {direction}")
        order_clause = "ORDER BY " + ", ".join(parts)
    elif pk_cols:
        order_clause = "ORDER BY " + ", ".join(f"`{pk}` ASC" for pk in pk_cols)

    # 数据查询（LIMIT/OFFSET 参数化）
    offset = (page_num - 1) * page_size
    data_params = dict(params)
    data_params["limit"] = page_size
    data_params["offset"] = offset
    data_sql = text(f"SELECT * FROM `{safe}` {where_clause} {order_clause} LIMIT :limit OFFSET :offset")
    result_rows = (await db.execute(data_sql, data_params)).mappings().all()

    # 列名列表（有数据取首行键，无数据回查 information_schema 列顺序）
    if result_rows:
        columns = list(result_rows[0].keys())
    else:
        col_sql = text(
            "SELECT COLUMN_NAME FROM information_schema.COLUMNS "
            "WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = :table "
            "ORDER BY ORDINAL_POSITION"
        )
        columns = list((await db.execute(col_sql, {"table": safe})).scalars().all())

    rows = [_row_to_jsonable(row) for row in result_rows]
    return {"rows": rows, "total": total, "columns": columns}


# 行转可序列化 dict（datetime/bytes 等非 JSON 原生类型统一转字符串）
def _row_to_jsonable(row) -> dict:
    obj = {}
    for key, value in row.items():
        if value is None:
            obj[key] = None
        elif isinstance(value, (str, int, float, bool)):
            obj[key] = value
        elif isinstance(value, (bytes, bytearray)):
            obj[key] = value.decode("utf-8", "ignore")
        else:
            obj[key] = str(value)
    return obj


# ========== GetCreateSQL ==========


# 查建表语句（SHOW CREATE TABLE，先校验表名存在再反引号拼接）
async def get_create_sql(db, table_name: str) -> dict:
    safe = await _validate_table_name(db, table_name)
    row = (await db.execute(text(f"SHOW CREATE TABLE `{safe}`"))).mappings().one()
    return {"tableName": safe, "createSql": row["Create Table"]}
