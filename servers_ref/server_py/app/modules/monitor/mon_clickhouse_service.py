# ClickHouse 监控服务（对齐 NestJS mon_clickhouse.service.ts）
# 9 端点支撑：表概览/列信息/数据浏览/建表语句/DDL 文件/schema 快照/schema diff/执行 DDL
# CH 走共享 HTTP 客户端（app.infra.clickhouse）；不可用时由客户端抛 ClickHouseUnavailable → main 映射 503
# 表名/列名先在 system.tables/columns 校验真实存在再反引号拼接，SQL 参数走 {name:Type} 占位（防注入）
import os
import re

from app.core.config import settings
from app.core.response import ApiException
from app.infra import clickhouse

_LIMIT = 500


# 数值兜底（CH JSONEachRow 大整型返回字符串、Nullable 列可能为 None；对齐 NestJS Number(x) 口径）
def _to_int(value) -> int:
    if value is None or value == "":
        return 0
    return int(value)


# ========== 验证 ==========


async def _validate_table_name(table_name: str) -> str:
    rows = await clickhouse.query(
        "SELECT name FROM system.tables WHERE database = currentDatabase() AND name = {name:String}",
        {"name": table_name},
    )
    if not rows:
        raise ApiException("表不存在")
    return rows[0]["name"]


async def _validate_column_name(table_name: str, column_name: str) -> str:
    rows = await clickhouse.query(
        "SELECT name FROM system.columns WHERE database = currentDatabase() AND table = {t:String} AND name = {n:String}",
        {"t": table_name, "n": column_name},
    )
    if not rows:
        raise ApiException("列不存在")
    return rows[0]["name"]


# ========== 表概览 ==========


async def get_tables() -> list[dict]:
    tables = await clickhouse.query(
        """
        SELECT
          name AS tableName, engine,
          total_rows AS totalRows, total_bytes AS totalBytes,
          partition_key AS partitionKey, sorting_key AS sortingKey,
          primary_key AS primaryKey, metadata_modification_time AS metadataModificationTime
        FROM system.tables
        WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View')
        ORDER BY name
        """
    )
    parts = await clickhouse.query(
        """
        SELECT
          table AS tableName, count() AS partitionCount, sum(rows) AS activeRows,
          sum(bytes_on_disk) AS diskBytes, min(min_date) AS minDate, max(max_date) AS maxDate
        FROM system.parts
        WHERE database = currentDatabase() AND active = 1
        GROUP BY table ORDER BY table
        """
    )
    parts_map = {p["tableName"]: p for p in parts}
    result = []
    for t in tables:
        p = parts_map.get(t["tableName"])
        result.append({
            "tableName": t["tableName"],
            "engine": t["engine"],
            "totalRows": _to_int(t["totalRows"]),
            "totalBytes": _to_int(t["totalBytes"]),
            "partitionKey": t["partitionKey"],
            "sortingKey": t["sortingKey"],
            "primaryKey": t["primaryKey"],
            "metadataModificationTime": t["metadataModificationTime"],
            "partitionCount": _to_int(p["partitionCount"]) if p else 0,
            "activeRows": _to_int(p["activeRows"]) if p else 0,
            "diskBytes": _to_int(p["diskBytes"]) if p else 0,
            "minDate": p["minDate"] if p else "",
            "maxDate": p["maxDate"] if p else "",
        })
    return result


# ========== 列信息 ==========


async def get_columns(table_name: str) -> list[dict]:
    safe = await _validate_table_name(table_name)
    return await clickhouse.query(
        """
        SELECT
          name AS columnName, type AS columnType,
          default_kind AS defaultKind, default_expression AS defaultExpression, comment,
          is_in_sorting_key AS isInSortingKey, is_in_primary_key AS isInPrimaryKey, is_in_partition_key AS isInPartitionKey
        FROM system.columns
        WHERE database = currentDatabase() AND table = {t:String}
        ORDER BY position
        """,
        {"t": safe},
    )


# ========== 数据浏览（分页 + 过滤 + 排序）==========


async def get_table_data(table_name: str, query: dict) -> dict:
    safe = await _validate_table_name(table_name)

    table_info = await clickhouse.query(
        "SELECT sorting_key AS sortingKey FROM system.tables WHERE database = currentDatabase() AND name = {t:String}",
        {"t": safe},
    )
    sorting_key = table_info[0]["sortingKey"] if table_info else ""

    where_clause = ""
    params: dict = {}
    filter_column = query.get("filterColumn")
    filter_value = query.get("filterValue")
    if filter_column and filter_value:
        safe_col = await _validate_column_name(safe, filter_column)
        if query.get("filterMode") == "exact":
            where_clause = f"WHERE `{safe_col}` = {{filterVal:String}}"
            params["filterVal"] = filter_value
        else:
            where_clause = f"WHERE toString(`{safe_col}`) LIKE {{filterVal:String}}"
            params["filterVal"] = f"%{filter_value}%"

    order_clause = ""
    order_by_column = query.get("orderByColumn")
    if order_by_column:
        safe_order_col = await _validate_column_name(safe, order_by_column)
        direction = "ASC" if query.get("isAsc") == "ascending" else "DESC"
        order_clause = f"ORDER BY `{safe_order_col}` {direction}"
    elif sorting_key:
        order_clause = f"ORDER BY {sorting_key}"

    take = query.get("take") or _LIMIT
    skip = query.get("skip") or 0

    count_rows = await clickhouse.query(f"SELECT count() AS total FROM `{safe}` {where_clause}", params)
    rows = await clickhouse.query(
        f"SELECT * FROM `{safe}` {where_clause} {order_clause} LIMIT {{lim:UInt32}} OFFSET {{off:UInt32}}",
        {**params, "lim": take, "off": skip},
    )
    total = int(count_rows[0]["total"]) if count_rows else 0

    if rows:
        columns = list(rows[0].keys())
    else:
        col_rows = await clickhouse.query(
            "SELECT name AS columnName FROM system.columns WHERE database = currentDatabase() AND table = {t:String} ORDER BY position",
            {"t": safe},
        )
        columns = [c["columnName"] for c in col_rows]

    return {"rows": rows, "total": total, "columns": columns}


# ========== 建表语句 ==========


async def get_create_sql(table_name: str) -> dict:
    safe = await _validate_table_name(table_name)
    rows = await clickhouse.query(f"SHOW CREATE TABLE `{safe}`")
    return {"tableName": safe, "createSql": rows[0]["statement"] if rows else ""}


# ========== DDL 文件 ==========


def _read_ddl_file() -> str:
    ddl_dir = settings.clickhouse_ddl_dir or os.path.join(os.getcwd(), "..", "..", "server_data", "shared", "clickhouse")
    ddl_path = os.path.join(ddl_dir, "clickhouse_ddl.sql")
    try:
        with open(ddl_path, encoding="utf-8") as f:
            raw = f.read()
        # DDL 用 __DB__ 占位模板，按当前库名替换
        return raw.replace("__DB__", settings.clickhouse_database)
    except OSError:
        import traceback
        traceback.print_exc()
        raise ApiException("clickhouse_ddl.sql 文件不存在")


def get_ddl_content() -> dict:
    return {"content": _read_ddl_file(), "database": settings.clickhouse_database}


# ========== Schema 快照 ==========


async def get_schema_snapshot() -> dict:
    tables = await clickhouse.query(
        """
        SELECT
          name AS tableName, engine, engine_full AS engineFull,
          partition_key AS partitionKey, sorting_key AS sortingKey,
          primary_key AS primaryKey, sampling_key AS samplingKey,
          create_table_query AS createTableQuery
        FROM system.tables
        WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View')
        ORDER BY name
        """
    )
    all_columns = await clickhouse.query(
        """
        SELECT table AS tableName, name, type, default_kind AS defaultKind, default_expression AS defaultExpression
        FROM system.columns WHERE database = currentDatabase()
        ORDER BY table, position
        """
    )

    columns_by_table: dict[str, list] = {}
    for col in all_columns:
        columns_by_table.setdefault(col["tableName"], []).append(
            {"name": col["name"], "type": col["type"], "defaultKind": col["defaultKind"], "defaultExpression": col["defaultExpression"]}
        )

    snapshot_tables = []
    for t in tables:
        ttl_match = re.search(r"TTL\s+(.+?)(?:\s+SETTINGS|\s*$)", t["createTableQuery"], re.IGNORECASE)
        snapshot_tables.append({
            "tableName": t["tableName"],
            "engine": t["engine"], "engineFull": t["engineFull"],
            "partitionKey": t["partitionKey"], "sortingKey": t["sortingKey"],
            "primaryKey": t["primaryKey"], "samplingKey": t["samplingKey"],
            "ttlExpression": ttl_match.group(1).strip() if ttl_match else "",
            "columns": columns_by_table.get(t["tableName"], []),
            "createTableSql": t["createTableQuery"],
        })
    return {"database": settings.clickhouse_database, "tables": snapshot_tables}


# ========== Schema Diff ==========


async def get_schema_diff() -> dict:
    content = _read_ddl_file()
    current_db = settings.clickhouse_database

    expected_tables = _parse_ddl_for_database(content, current_db)
    expected_mvs = _parse_ddl_materialized_views(content, current_db)

    actual_tables = await clickhouse.query(
        """
        SELECT name, engine, engine_full AS engineFull, partition_key AS partitionKey,
               sorting_key AS sortingKey, create_table_query AS createTableQuery
        FROM system.tables WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View')
        """
    )
    actual_columns = await clickhouse.query(
        """
        SELECT table, name, type, default_kind AS defaultKind, default_expression AS defaultExpression
        FROM system.columns WHERE database = currentDatabase() ORDER BY table, position
        """
    )
    actual_mvs = await clickhouse.query(
        """
        SELECT name, create_table_query AS createTableQuery
        FROM system.tables WHERE database = currentDatabase() AND engine = 'MaterializedView'
        """
    )

    actual_table_map = {t["name"]: t for t in actual_tables}
    actual_col_map: dict[str, list] = {}
    for col in actual_columns:
        actual_col_map.setdefault(col["table"], []).append(
            {"name": col["name"], "type": col["type"], "defaultKind": col["defaultKind"], "defaultExpression": col["defaultExpression"]}
        )

    diffs = []
    for table_name, expected in expected_tables.items():
        actual_table = actual_table_map.get(table_name)
        if not actual_table:
            diffs.append({
                "tableName": table_name, "status": "missing",
                "missingColumns": expected["columns"], "typeChanges": [], "defaultChanges": [], "extraColumns": [],
                "engineDiff": None, "sortingKeyDiff": None, "partitionKeyDiff": None, "ttlDiff": None,
            })
            continue

        actual_cols = actual_col_map.get(table_name, [])
        actual_col_by_name = {c["name"]: c for c in actual_cols}

        missing_columns = []
        type_changes = []
        default_changes = []
        for exp_col in expected["columns"]:
            actual = actual_col_by_name.get(exp_col["name"])
            if not actual:
                missing_columns.append(exp_col)
            else:
                if _normalize_type(exp_col["type"]) != _normalize_type(actual["type"]):
                    type_changes.append({"name": exp_col["name"], "expected": exp_col["type"], "actual": actual["type"]})
                exp_def = " ".join(x for x in [exp_col["defaultKind"], exp_col["defaultExpression"]] if x)
                act_def = " ".join(x for x in [actual["defaultKind"], actual["defaultExpression"]] if x)
                if _normalize_default(exp_def) != _normalize_default(act_def):
                    default_changes.append({"name": exp_col["name"], "expected": exp_def or "(none)", "actual": act_def or "(none)"})

        expected_col_names = {c["name"] for c in expected["columns"]}
        extra_columns = [c["name"] for c in actual_cols if c["name"] not in expected_col_names]

        actual_engine_part = _extract_engine_part(actual_table["engineFull"])
        engine_diff = ({"expected": expected["engineFull"], "actual": actual_engine_part}
                       if _normalize_engine(expected["engineFull"]) != _normalize_engine(actual_engine_part) else None)
        sorting_key_diff = ({"expected": expected["sortingKey"], "actual": actual_table["sortingKey"]}
                            if expected["sortingKey"] and _normalize_key(expected["sortingKey"]) != _normalize_key(actual_table["sortingKey"]) else None)
        partition_key_diff = ({"expected": expected["partitionKey"], "actual": actual_table["partitionKey"]}
                              if expected["partitionKey"] and _normalize_key(expected["partitionKey"]) != _normalize_key(actual_table["partitionKey"]) else None)

        actual_ttl = _extract_ttl_from_create_query(actual_table["createTableQuery"])
        ttl_diff = ({"expected": expected["ttl"] or "(none)", "actual": actual_ttl or "(none)"}
                    if (expected["ttl"] or actual_ttl) and _normalize_ttl(expected["ttl"]) != _normalize_ttl(actual_ttl) else None)

        has_drift = (missing_columns or type_changes or default_changes or extra_columns
                     or engine_diff or sorting_key_diff or partition_key_diff or ttl_diff)
        diffs.append({
            "tableName": table_name, "status": "drift" if has_drift else "ok",
            "missingColumns": missing_columns, "typeChanges": type_changes, "defaultChanges": default_changes, "extraColumns": extra_columns,
            "engineDiff": engine_diff, "sortingKeyDiff": sorting_key_diff, "partitionKeyDiff": partition_key_diff, "ttlDiff": ttl_diff,
        })

    expected_names = set(expected_tables.keys())
    unexpected_tables = [t["name"] for t in actual_tables if t["name"] not in expected_names]

    actual_mv_map = {mv["name"]: mv for mv in actual_mvs}
    mv_diffs = []
    for expected in expected_mvs:
        actual = actual_mv_map.get(expected["name"])
        if not actual:
            mv_diffs.append({"name": expected["name"], "status": "missing", "toTableDiff": None, "selectDiff": None})
            continue
        actual_to = _extract_mv_to_table(actual["createTableQuery"])
        to_table_diff = ({"expected": expected["toTable"], "actual": actual_to}
                         if expected["toTable"] and actual_to and _normalize_key(expected["toTable"]) != _normalize_key(actual_to) else None)
        actual_select = _normalize_mv_select(_extract_mv_select(actual["createTableQuery"]))
        expected_select = _normalize_mv_select(expected["selectBody"])
        select_diff = ({"expected": expected["selectBody"], "actual": _extract_mv_select(actual["createTableQuery"])}
                       if expected_select and actual_select and expected_select != actual_select else None)
        has_drift = to_table_diff or select_diff
        mv_diffs.append({"name": expected["name"], "status": "drift" if has_drift else "ok", "toTableDiff": to_table_diff, "selectDiff": select_diff})

    expected_mv_names = {mv["name"] for mv in expected_mvs}
    unexpected_mvs = [mv["name"] for mv in actual_mvs if mv["name"] not in expected_mv_names]

    return {"database": current_db, "diffs": diffs, "unexpectedTables": unexpected_tables, "mvDiffs": mv_diffs, "unexpectedMvs": unexpected_mvs}


# ========== 执行 DDL ==========


async def execute_ddl() -> dict:
    content = _read_ddl_file()
    current_db = settings.clickhouse_database
    statements = _split_sql_statements(content)

    results: dict = {"total": len(statements), "executed": 0, "skipped": 0, "warnings": [], "errors": []}
    skipped_clone_tables: set[str] = set()

    for stmt in statements:
        target_db = _extract_target_database(stmt)

        if re.match(r"^\s*CREATE\s+DATABASE\b", stmt, re.IGNORECASE):
            results["skipped"] += 1
            continue
        if target_db and target_db != current_db:
            results["skipped"] += 1
            continue
        if not target_db:
            results["skipped"] += 1
            continue

        alter_db_table = re.search(r"ALTER\s+TABLE\s+(\w+\.\w+)", stmt, re.IGNORECASE)
        if alter_db_table and alter_db_table.group(1) in skipped_clone_tables:
            results["skipped"] += 1
            continue

        clone_match = re.search(r"CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+\.\w+)\s+AS\s+(\w+)\.(\w+)", stmt, re.IGNORECASE)
        if clone_match:
            full_target = clone_match.group(1)
            source_key = f"{clone_match.group(2)}.{clone_match.group(3)}"
            source_stmt = None
            for s in statements:
                m = re.search(r"CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+\.\w+)\s*\(", s, re.IGNORECASE)
                if m and m.group(1) == source_key:
                    source_stmt = s
                    break
            if source_stmt:
                rewritten = re.sub(rf"\b{re.escape(source_key)}\b", full_target, source_stmt, count=1)
                try:
                    await clickhouse.command(rewritten)
                    results["executed"] += 1
                except Exception as e:
                    import traceback
                    traceback.print_exc()
                    results["errors"].append({"sql": rewritten[:200] + "..." if len(rewritten) > 200 else rewritten, "error": str(e)})
                    skipped_clone_tables.add(full_target)
                continue
            results["skipped"] += 1
            skipped_clone_tables.add(full_target)
            results["warnings"].append(f"跳过: DDL 中无 {source_key} 的完整建表定义")
            continue

        try:
            await clickhouse.command(stmt)
            results["executed"] += 1
        except Exception as e:
            import traceback
            traceback.print_exc()
            results["errors"].append({"sql": stmt[:200] + "..." if len(stmt) > 200 else stmt, "error": str(e)})

    # 自动补列 + drift 告警
    diff = await get_schema_diff()
    for table_diff in diff["diffs"]:
        if table_diff["status"] == "missing":
            continue
        for col in table_diff["missingColumns"]:
            default_clause = f" {col['defaultKind']} {col['defaultExpression']}" if col["defaultKind"] else ""
            alter_sql = f"ALTER TABLE `{current_db}`.`{table_diff['tableName']}` ADD COLUMN IF NOT EXISTS `{col['name']}` {col['type']}{default_clause}"
            results["total"] += 1
            try:
                await clickhouse.command(alter_sql)
                results["executed"] += 1
            except Exception as e:
                import traceback
                traceback.print_exc()
                results["errors"].append({"sql": alter_sql, "error": str(e)})
        for tc in table_diff["typeChanges"]:
            results["warnings"].append(f"{table_diff['tableName']}.{tc['name']} 类型不一致(期望 {tc['expected']}, 实际 {tc['actual']}), 需手动 MODIFY COLUMN")
        for dc in table_diff["defaultChanges"]:
            results["warnings"].append(f"{table_diff['tableName']}.{dc['name']} 默认值不一致(期望 {dc['expected']}, 实际 {dc['actual']}), 需手动 MODIFY COLUMN")
        if table_diff["engineDiff"]:
            results["warnings"].append(f"{table_diff['tableName']} 引擎不一致(期望 {table_diff['engineDiff']['expected']}, 实际 {table_diff['engineDiff']['actual']}), 需手动重建表")
        if table_diff["sortingKeyDiff"]:
            results["warnings"].append(f"{table_diff['tableName']} 排序键不一致(期望 {table_diff['sortingKeyDiff']['expected']}, 实际 {table_diff['sortingKeyDiff']['actual']}), 需手动重建表")
        if table_diff["partitionKeyDiff"]:
            results["warnings"].append(f"{table_diff['tableName']} 分区键不一致(期望 {table_diff['partitionKeyDiff']['expected']}, 实际 {table_diff['partitionKeyDiff']['actual']}), 需手动重建表")
        if table_diff["ttlDiff"]:
            results["warnings"].append(f"{table_diff['tableName']} TTL 不一致(期望 {table_diff['ttlDiff']['expected']}, 实际 {table_diff['ttlDiff']['actual']}), 需手动 MODIFY TTL")
        if table_diff["extraColumns"]:
            results["warnings"].append(f"{table_diff['tableName']} 实际多出列 {', '.join(table_diff['extraColumns'])}(DDL 未定义, 不自动删除)")

    for mv in diff["mvDiffs"]:
        if mv["status"] == "missing":
            results["warnings"].append(f"物化视图 {mv['name']} 缺失(DDL 有定义但库中没有), 需手动创建")
        elif mv["status"] == "drift":
            if mv["toTableDiff"]:
                results["warnings"].append(f"物化视图 {mv['name']} 目标表不一致(期望 {mv['toTableDiff']['expected']}, 实际 {mv['toTableDiff']['actual']}), 需手动重建")
            if mv["selectDiff"]:
                results["warnings"].append(f"物化视图 {mv['name']} SELECT 不一致, 需手动重建")
    if diff["unexpectedTables"]:
        results["warnings"].append(f"DDL 外的额外表: {', '.join(diff['unexpectedTables'])}(不自动删除)")
    if diff["unexpectedMvs"]:
        results["warnings"].append(f"DDL 外的额外物化视图: {', '.join(diff['unexpectedMvs'])}(不自动删除)")

    print(f"[clickhouse] DDL executed={results['executed']} skipped={results['skipped']} warnings={len(results['warnings'])} errors={len(results['errors'])}")
    return results


# ========== SQL 解析工具函数（对齐 NestJS）==========


def _split_sql_statements(sql: str) -> list[str]:
    statements: list[str] = []
    current = ""
    in_single_quote = in_double_quote = in_backtick = in_line_comment = in_block_comment = False

    i = 0
    while i < len(sql):
        ch = sql[i]
        nxt = sql[i + 1] if i + 1 < len(sql) else ""

        if in_line_comment:
            if ch == "\n":
                in_line_comment = False
            i += 1
            continue
        if in_block_comment:
            if ch == "*" and nxt == "/":
                i += 1
                in_block_comment = False
            i += 1
            continue
        if in_single_quote:
            current += ch
            if ch == "\\":
                current += nxt
                i += 1
            elif ch == "'" and nxt == "'":
                current += "'"
                i += 1
            elif ch == "'":
                in_single_quote = False
            i += 1
            continue
        if in_double_quote:
            current += ch
            if ch == '"':
                in_double_quote = False
            i += 1
            continue
        if in_backtick:
            current += ch
            if ch == "`":
                in_backtick = False
            i += 1
            continue

        if ch == "-" and nxt == "-":
            in_line_comment = True
            i += 2
            continue
        if ch == "/" and nxt == "*":
            in_block_comment = True
            i += 2
            continue
        if ch == "'":
            in_single_quote = True
            current += ch
            i += 1
            continue
        if ch == '"':
            in_double_quote = True
            current += ch
            i += 1
            continue
        if ch == "`":
            in_backtick = True
            current += ch
            i += 1
            continue
        if ch == ";":
            trimmed = current.strip()
            if trimmed:
                statements.append(trimmed)
            current = ""
            i += 1
            continue

        current += ch
        i += 1

    trimmed = current.strip()
    if trimmed:
        statements.append(trimmed)
    return statements


def _extract_target_database(sql: str) -> str | None:
    m = re.search(r"CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.", sql, re.IGNORECASE)
    if m:
        return m.group(1)
    m = re.search(r"ALTER\s+TABLE\s+(\w+)\.", sql, re.IGNORECASE)
    if m:
        return m.group(1)
    m = re.search(r"CREATE\s+MATERIALIZED\s+VIEW\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.", sql, re.IGNORECASE)
    if m:
        return m.group(1)
    return None


# ========== DDL 文件解析 ==========


def _parse_ddl_for_database(content: str, target_db: str) -> dict[str, dict]:
    statements = _split_sql_statements(content)
    all_defs: dict[str, dict] = {}
    clones: dict[str, str] = {}

    for stmt in statements:
        if re.match(r"^\s*CREATE\s+DATABASE\b", stmt, re.IGNORECASE):
            continue
        if re.match(r"^\s*CREATE\s+MATERIALIZED\s+VIEW\b", stmt, re.IGNORECASE):
            continue

        clone_match = re.search(r"CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s+AS\s+(\w+)\.(\w+)", stmt, re.IGNORECASE)
        if clone_match:
            clones[f"{clone_match.group(1)}.{clone_match.group(2)}"] = f"{clone_match.group(3)}.{clone_match.group(4)}"
            continue

        create_match = re.search(r"CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s*\(", stmt, re.IGNORECASE)
        if create_match:
            full_key = f"{create_match.group(1)}.{create_match.group(2)}"
            all_defs[full_key] = {
                "columns": _parse_create_table_columns(stmt),
                "engineFull": _extract_engine_full_from_ddl(stmt),
                "partitionKey": _extract_clause_between(stmt, "PARTITION BY", ["ORDER BY", "PRIMARY KEY", "TTL", "SETTINGS"]),
                "sortingKey": _extract_clause_between(stmt, "ORDER BY", ["TTL", "SETTINGS", "SAMPLE BY"]),
                "ttl": _extract_clause_between(stmt, "TTL", ["SETTINGS"]),
            }
            continue

        alter_match = re.search(r"ALTER\s+TABLE\s+(\w+)\.(\w+)\s+ADD\s+COLUMN\s+(?:IF\s+NOT\s+EXISTS\s+)?", stmt, re.IGNORECASE)
        if alter_match:
            full_key = f"{alter_match.group(1)}.{alter_match.group(2)}"
            rest = stmt[alter_match.end():]
            col = _parse_column_def(rest)
            existing = all_defs.get(full_key)
            if col and existing and not any(c["name"] == col["name"] for c in existing["columns"]):
                existing["columns"].append(col)

    result: dict[str, dict] = {}
    for full_key, ddl_def in all_defs.items():
        db, table = full_key.split(".")
        if db == target_db:
            result[table] = ddl_def

    for full_key, source_key in clones.items():
        db, table = full_key.split(".")
        if db != target_db:
            continue
        source = all_defs.get(source_key)
        if source:
            result[table] = {
                "columns": list(source["columns"]),
                "engineFull": source["engineFull"],
                "partitionKey": source["partitionKey"],
                "sortingKey": source["sortingKey"],
                "ttl": source["ttl"],
            }

    for stmt in statements:
        alter_match = re.search(r"ALTER\s+TABLE\s+(\w+)\.(\w+)\s+ADD\s+COLUMN\s+(?:IF\s+NOT\s+EXISTS\s+)?", stmt, re.IGNORECASE)
        if not alter_match:
            continue
        db, table = alter_match.group(1), alter_match.group(2)
        if db != target_db:
            continue
        existing = result.get(table)
        if not existing:
            continue
        rest = stmt[alter_match.end():]
        col = _parse_column_def(rest)
        if col and not any(c["name"] == col["name"] for c in existing["columns"]):
            existing["columns"].append(col)

    return result


def _strip_line_comments(sql: str) -> str:
    result = ""
    in_quote = False
    i = 0
    while i < len(sql):
        ch = sql[i]
        if in_quote:
            result += ch
            if ch == "'" and i + 1 < len(sql) and sql[i + 1] == "'":
                result += "'"
                i += 2
                continue
            if ch == "'":
                in_quote = False
            i += 1
            continue
        if ch == "'":
            in_quote = True
            result += ch
            i += 1
            continue
        if ch == "-" and i + 1 < len(sql) and sql[i + 1] == "-":
            nl = sql.find("\n", i)
            i = len(sql) if nl == -1 else nl
            continue
        result += ch
        i += 1
    return result


def _parse_create_table_columns(sql: str) -> list[dict]:
    body_start = sql.find("(")
    if body_start == -1:
        return []

    depth = 1
    i = body_start + 1
    while i < len(sql) and depth > 0:
        ch = sql[i]
        if ch == "'":
            i += 1
            while i < len(sql) and sql[i] != "'":
                i += 1
            i += 1
            continue
        if ch == "(":
            depth += 1
        if ch == ")":
            depth -= 1
        i += 1
    raw_body = sql[body_start + 1:i - 1]
    body = _strip_line_comments(raw_body)

    parts: list[str] = []
    current = ""
    depth = 0
    for ch in body:
        if ch == "(":
            depth += 1
        if ch == ")":
            depth -= 1
        if ch == "," and depth == 0:
            parts.append(current.strip())
            current = ""
        else:
            current += ch
    if current.strip():
        parts.append(current.strip())

    cols = [_parse_column_def(p) for p in parts]
    return [c for c in cols if c is not None]


def _parse_column_def(line: str) -> dict | None:
    trimmed = line.strip()
    if not trimmed:
        return None

    name_match = re.match(r"^`?(\w+)`?\s+", trimmed)
    if not name_match:
        return None
    name = name_match.group(1)
    pos = name_match.end()

    type_str = ""
    depth = 0
    while pos < len(trimmed):
        ch = trimmed[pos]
        if ch == "(":
            depth += 1
        if ch == ")":
            depth -= 1
        if ch == " " and depth == 0:
            break
        type_str += ch
        pos += 1

    if not type_str:
        return None

    default_kind = ""
    default_expression = ""
    rest = trimmed[pos:].strip()
    def_match = re.match(r"^(DEFAULT|MATERIALIZED|ALIAS)\s+", rest, re.IGNORECASE)
    if def_match:
        default_kind = def_match.group(1).upper()
        expr = rest[def_match.end():]
        expr = re.sub(r"\s+AFTER\s+\S+\s*$", "", expr, flags=re.IGNORECASE)
        expr = re.sub(r"\s+COMMENT\s+'(?:[^'\\]|\\.)*'\s*$", "", expr, flags=re.IGNORECASE)
        default_expression = expr.strip()

    return {"name": name, "type": type_str, "defaultKind": default_kind, "defaultExpression": default_expression}


def _extract_engine_full_from_ddl(sql: str) -> str:
    m = re.search(r"\)\s*ENGINE\s*=\s*(\w+(?:\([^)]*\))?)", sql, re.IGNORECASE)
    return m.group(1) if m else ""


def _extract_clause_between(sql: str, start_keyword: str, stop_keywords: list[str]) -> str:
    engine_match = re.search(r"\)\s*ENGINE\b", sql, re.IGNORECASE)
    if not engine_match:
        return ""
    after_engine = sql[engine_match.start():]

    start_match = re.search(rf"\b{start_keyword}\s+", after_engine, re.IGNORECASE)
    if not start_match:
        return ""

    start = start_match.end()
    end = len(after_engine)
    for stop in stop_keywords:
        stop_match = re.search(rf"\b{stop}\b", after_engine[start:], re.IGNORECASE)
        if stop_match and start + stop_match.start() < end:
            end = start + stop_match.start()

    return after_engine[start:end].strip()


def _normalize_key(key: str) -> str:
    s = key.strip()
    if s.startswith("(") and s.endswith(")"):
        s = s[1:-1]
    return re.sub(r"\s+", " ", s).strip()


_DECIMAL_PRECISION = {32: 9, 64: 18, 128: 38, 256: 76}


def _normalize_type(type_str: str) -> str:
    m = re.match(r"^Decimal(\d+)\((\d+)\)$", type_str)
    if m:
        precision = _DECIMAL_PRECISION.get(int(m.group(1)))
        if precision:
            return f"Decimal({precision}, {m.group(2)})"
    nm = re.match(r"^(Nullable|LowCardinality|Array)\((.+)\)$", type_str)
    if nm:
        return f"{nm.group(1)}({_normalize_type(nm.group(2))})"
    return type_str


def _normalize_default(default: str) -> str:
    return re.sub(r"\s+", " ", default).strip().lower()


def _extract_engine_part(engine_full: str) -> str:
    m = re.match(r"^(\w+(?:\([^)]*\))?)", engine_full)
    return m.group(1) if m else engine_full


def _normalize_engine(engine: str) -> str:
    return re.sub(r"\(\)$", "", re.sub(r"\s+", "", engine))


def _normalize_ttl(ttl: str) -> str:
    s = re.sub(r"\s+", " ", ttl).strip().lower()
    s = re.sub(r"interval\s+(\d+)\s+(second|minute|hour|day|week|month|quarter|year)",
               lambda m: f"tointerval{m.group(2)}({m.group(1)})", s)
    s = re.sub(r"\s+delete\s*$", "", s)
    return s


def _extract_ttl_from_create_query(sql: str) -> str:
    m = re.search(r"\bTTL\s+(.+?)(?:\s+SETTINGS\b|\s*$)", sql, re.IGNORECASE)
    return m.group(1).strip() if m else ""


def _extract_mv_to_table(sql: str) -> str:
    m = re.search(r"\bTO\s+(?:\w+\.)?(\w+)", sql, re.IGNORECASE)
    return m.group(1) if m else ""


def _extract_mv_select(sql: str) -> str:
    m = re.search(r"\bAS\s+(SELECT\b.+)", sql, re.IGNORECASE | re.DOTALL)
    return m.group(1) if m else ""


def _normalize_mv_select(select: str) -> str:
    s = select.replace("`", "")
    s = re.sub(r"\b\w+\.", "", s)
    s = re.sub(r"\s+", " ", s)
    s = re.sub(r"\s*,\s*", ", ", s)
    s = re.sub(r"\(\s+", "(", s)
    s = re.sub(r"\s+\)", ")", s)
    return s.strip().lower()


def _parse_ddl_materialized_views(content: str, target_db: str) -> list[dict]:
    statements = _split_sql_statements(content)
    result = []
    for stmt in statements:
        m = re.search(r"CREATE\s+MATERIALIZED\s+VIEW\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s+TO\s+(?:\w+\.)?(\w+)\s+AS\s+(SELECT\b.+)", stmt, re.IGNORECASE | re.DOTALL)
        if not m:
            continue
        if m.group(1) != target_db:
            continue
        result.append({"name": m.group(2), "toTable": m.group(3), "selectBody": m.group(4)})
    return result
