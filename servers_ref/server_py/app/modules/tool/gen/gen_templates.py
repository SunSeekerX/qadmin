# 代码生成模板（纯函数）：GenTable + 列 dict -> 各产物源码字符串
# 产物面向 server_py 技术栈：Python(FastAPI entity/dto/service/router 仿既有范式) + Vue3/ElementPlus(index.vue + api.js) + 菜单 SQL
# 输入 columns 为 dict 列表（来自 gen_table_column 行转 dict），字段名 camelCase 对齐前端

# 实体基类已提供的列（生成实体/DTO 时跳过），等价 BaseEntity
BASE_COLUMNS = {
    "create_time",
    "update_time",
    "create_by",
    "update_by",
    "remark",
    "version",
    "del_flag",
    "tenant_id",
}

# 导入表名时尝试剥离的前缀
_STRIP_PREFIXES = ["sys_", "biz_", "infra_", "gen_", "t_"]


# 剥离表前缀
def strip_table_prefix(table_name: str) -> str:
    for prefix in _STRIP_PREFIXES:
        if table_name.startswith(prefix):
            return table_name[len(prefix):]
    return table_name


# snake_case -> camelCase
def to_camel_case(text: str) -> str:
    parts = text.split("_")
    if not parts:
        return text
    head = parts[0]
    tail = "".join(p[:1].upper() + p[1:] for p in parts[1:] if p)
    return head + tail


# snake_case -> PascalCase
def to_pascal_case(text: str) -> str:
    camel = to_camel_case(text)
    return camel[:1].upper() + camel[1:] if camel else camel


# MySQL 列类型 -> RuoYi Java 类型（前端字段编辑下拉用的就是这套值）
def mysql_to_java_type(column_type: str) -> str:
    t = (column_type or "").lower()
    if t.startswith("bigint"):
        return "Long"
    if t.startswith("int") or t.startswith("tinyint") or t.startswith("smallint") or t.startswith("mediumint"):
        return "Integer"
    if t.startswith("decimal") or t.startswith("numeric"):
        return "BigDecimal"
    if t.startswith("float") or t.startswith("double"):
        return "Double"
    if t.startswith("bit") or t.startswith("bool"):
        return "Boolean"
    if t.startswith("date") or t.startswith("time") or t.startswith("timestamp") or t.startswith("year"):
        return "Date"
    return "String"


# Java 类型 -> Python 类型注解（生成 entity/dto 用）
def java_to_py_type(java_type: str) -> str:
    if java_type in ("Long", "Integer"):
        return "int"
    if java_type in ("Double", "BigDecimal"):
        return "float"
    if java_type == "Boolean":
        return "bool"
    if java_type == "Date":
        return "datetime"
    return "str"


# Java 类型 -> TypeScript 类型（生成前端 api/vue 用）
def java_to_ts_type(java_type: str) -> str:
    if java_type in ("Long", "Integer", "Double", "BigDecimal"):
        return "number"
    if java_type == "Boolean":
        return "boolean"
    return "string"


# Java 类型 -> SQLAlchemy 列类型（生成 entity 用）
def java_to_sa_type(java_type: str, column_type: str) -> str:
    if java_type in ("Long", "Integer"):
        return "Integer"
    if java_type in ("Double", "BigDecimal"):
        return "Numeric"
    if java_type == "Boolean":
        return "Integer"
    if java_type == "Date":
        return "DateTime"
    length = parse_column_length(column_type)
    if length:
        return f"String({length})"
    return "String(255)"


# 解析 varchar(64) -> 64
def parse_column_length(column_type: str):
    import re

    match = re.search(r"\((\d+)", column_type or "")
    if not match:
        return None
    try:
        return int(match.group(1))
    except ValueError:
        return None


# 按列名 + Java 类型推断前端展示控件类型
def infer_html_type(column_name: str, java_type: str, is_text: bool) -> str:
    import re

    name = (column_name or "").lower()
    if re.search(r"(image|avatar|photo|cover|icon)", name):
        return "imageUpload"
    if re.search(r"(file|attachment)", name):
        return "fileUpload"
    if is_text or re.search(r"(content|detail|description|remark|intro)", name):
        return "textarea"
    if java_type == "Date":
        return "datetime"
    if re.search(r"(type|status|sex|gender|state|level|flag)$", name) or name.startswith("is_"):
        return "select"
    return "input"


# 是否文本大字段
def is_text_type(column_type: str) -> bool:
    import re

    return bool(re.search(r"text|json|blob", column_type or "", re.IGNORECASE))


# 去掉单引号/换行，防注入模板字符串
def _safe(text) -> str:
    return (text or "").replace("'", "").replace("\n", " ")


# ========== 渲染上下文 ==========
# table/columns 均为平铺 dict（行转 dict），字段名 camelCase
def _build_ctx(table: dict, columns: list[dict]) -> dict:
    table_name = table.get("tableName") or ""
    class_name = table.get("className") or to_pascal_case(strip_table_prefix(table_name))
    business_name = table.get("businessName") or to_camel_case(strip_table_prefix(table_name))
    module_name = table.get("moduleName") or "system"
    function_name = table.get("functionName") or table.get("tableComment") or class_name
    pk = next((c for c in columns if c.get("isPk") == "1"), columns[0] if columns else None)
    pk_field = pk.get("javaField") if pk else "id"
    pk_column = pk.get("columnName") if pk else "id"
    return {
        "table": table,
        "columns": columns,
        "tableName": table_name,
        "className": class_name,
        "entityVar": (class_name[:1].lower() + class_name[1:]) if class_name else class_name,
        "businessName": business_name,
        "moduleName": module_name,
        "functionName": function_name,
        "routePath": f"{module_name}/{business_name}",
        "perm": f"{module_name}:{business_name}",
        "pk": pk,
        "pkField": pk_field,
        "pkColumn": pk_column,
    }


# 业务列：剔除主键与基类列
def _biz_columns(columns: list[dict]) -> list[dict]:
    return [c for c in columns if c.get("isPk") != "1" and c.get("columnName") not in BASE_COLUMNS]


# ========== Python entity（仿 config_entities.py 范式）==========
def render_entity(table: dict, columns: list[dict]) -> str:
    ctx = _build_ctx(table, columns)
    lines: list[str] = []
    lines.append(f"# {ctx['functionName']}实体：列定义对齐表 {ctx['tableName']}")
    lines.append("# 全局表，继承 BaseEntity（对齐 NestJS GenTable extends BaseEntity）")
    lines.append("from datetime import datetime")
    lines.append("")
    lines.append("from sqlalchemy import DateTime, Integer, Numeric, String")
    lines.append("from sqlalchemy.orm import Mapped, mapped_column")
    lines.append("")
    lines.append("from app.db.base import Base, BaseEntity")
    lines.append("")
    lines.append("")
    lines.append(f"class {ctx['className']}(Base, BaseEntity):")
    lines.append(f'    __tablename__ = "{ctx["tableName"]}"')
    # 主键（属性名用 snake_case 列名，对齐 server_py 既有 entity 约定）
    lines.append(
        f'    {ctx["pkColumn"]}: Mapped[int] = mapped_column("{ctx["pkColumn"]}", Integer, primary_key=True, autoincrement=True)'
    )
    # 业务列：属性名用 snake_case 列名（与 service _to_dict / 赋值保持一致）
    for col in _biz_columns(columns):
        py_type = java_to_py_type(col.get("javaType"))
        sa_type = java_to_sa_type(col.get("javaType"), col.get("columnType") or "")
        col_name = col.get("columnName")
        comment = col.get("columnComment") or col_name
        if py_type == "str":
            default = ', default=""'
        elif py_type == "int":
            default = ", default=0"
        elif py_type == "float":
            default = ", default=0"
        else:
            default = ""
        lines.append(f"    # {comment}")
        lines.append(
            f'    {col_name}: Mapped[{py_type}] = mapped_column("{col_name}", {sa_type}{default})'
        )
    lines.append("")
    return "\n".join(lines)


# ========== Python dto（仿 config_dto.py 范式）==========
def render_dto(table: dict, columns: list[dict]) -> str:
    ctx = _build_ctx(table, columns)
    biz = _biz_columns(columns)
    query_cols = [c for c in columns if c.get("isQuery") == "1" and c.get("isPk") != "1"]
    form_cols = [c for c in biz if c.get("isInsert") == "1" or c.get("isEdit") == "1"]
    lines: list[str] = []
    lines.append(f"# {ctx['functionName']}入参：字段 camelCase 对齐前端")
    lines.append("from typing import Optional")
    lines.append("")
    lines.append("from pydantic import BaseModel")
    lines.append("")
    lines.append("")
    # 列表查询
    lines.append(f"# 分页查询")
    lines.append(f"class {ctx['className']}ListDto(BaseModel):")
    lines.append("    pageNum: Optional[int] = None")
    lines.append("    pageSize: Optional[int] = None")
    if not query_cols:
        lines.append("    # TODO 无查询字段，按需补充")
    for col in query_cols:
        ts = java_to_py_type(col.get("javaType"))
        lines.append(f"    {col.get('javaField')}: Optional[{ts}] = None")
    lines.append("")
    lines.append("")
    # 新增/修改
    lines.append(f"# 新增/修改（{ctx['pkField']} 缺省为新增）")
    lines.append(f"class {ctx['className']}SaveDto(BaseModel):")
    lines.append(f"    {ctx['pkField']}: Optional[int] = None")
    if not form_cols:
        lines.append("    # TODO 无表单字段，按需补充")
    for col in form_cols:
        py_type = java_to_py_type(col.get("javaType"))
        required = col.get("isRequired") == "1"
        if required:
            lines.append(f"    {col.get('javaField')}: {py_type}")
        else:
            lines.append(f"    {col.get('javaField')}: Optional[{py_type}] = None")
    lines.append("")
    return "\n".join(lines)


# ========== Python service（仿 config_service.py 范式）==========
def render_service(table: dict, columns: list[dict]) -> str:
    ctx = _build_ctx(table, columns)
    cls = ctx["className"]
    biz = _biz_columns(columns)
    query_cols = [c for c in columns if c.get("isQuery") == "1" and c.get("isPk") != "1"]
    list_cols = [c for c in columns if c.get("isList") == "1"]
    form_cols = [c for c in biz if c.get("isInsert") == "1" or c.get("isEdit") == "1"]
    pk_field = ctx["pkField"]
    pk_column = ctx["pkColumn"]
    lines: list[str] = []
    lines.append(f"# {ctx['functionName']}服务（CRUD 全套，仿 config_service.py 范式）")
    lines.append("from sqlalchemy import delete, func, select")
    lines.append("")
    lines.append("from app.core.response import ApiException")
    lines.append("from app.libs import utc_now")
    lines.append(f"from .{ctx['businessName']}_entities import {cls}")
    lines.append("")
    lines.append("")
    # 行转 dict
    lines.append("# 行转 dict（字段平铺）")
    lines.append(f"def _to_dict(row: {cls}) -> dict:")
    lines.append("    return {")
    lines.append(f'        "{pk_field}": row.{pk_column},')
    for col in biz:
        field = col.get("javaField")
        lines.append(f'        "{field}": row.{_field_attr(col)},')
    lines.append('        "createTime": row.create_time,')
    lines.append('        "updateTime": row.update_time,')
    lines.append('        "remark": row.remark,')
    lines.append("    }")
    lines.append("")
    lines.append("")
    # 分页
    lines.append("# 分页查询")
    lines.append("async def list_page(db, query: dict) -> tuple[list[dict], int]:")
    lines.append(f"    stmt = select({cls})")
    for col in query_cols:
        field = col.get("javaField")
        if col.get("queryType") == "LIKE":
            lines.append(f'    if query.get("{field}"):')
            lines.append(f'        stmt = stmt.where({cls}.{_field_attr(col)}.like(f"%{{query[\'{field}\']}}%"))')
        else:
            lines.append(f'    if query.get("{field}") is not None:')
            lines.append(f'        stmt = stmt.where({cls}.{_field_attr(col)} == query["{field}"])')
    lines.append("    total = (await db.execute(select(func.count()).select_from(stmt.subquery()))).scalar_one()")
    lines.append('    page_num = query.get("pageNum") or 1')
    lines.append('    page_size = query.get("pageSize") or 10')
    lines.append(f"    stmt = stmt.order_by({cls}.{pk_column}.desc()).offset((page_num - 1) * page_size).limit(page_size)")
    lines.append("    rows = (await db.execute(stmt)).scalars().all()")
    lines.append("    return [_to_dict(row) for row in rows], total")
    lines.append("")
    lines.append("")
    # 单条
    lines.append("# 按 id 查询单条")
    lines.append(f"async def get_by_id(db, {pk_field}: int) -> dict | None:")
    lines.append(f"    row = (await db.execute(select({cls}).where({cls}.{pk_column} == {pk_field}))).scalar_one_or_none()")
    lines.append("    return _to_dict(row) if row else None")
    lines.append("")
    lines.append("")
    # 新增
    lines.append("# 新增（时间显式控制）")
    lines.append("async def create(db, dto: dict, oper: str) -> None:")
    lines.append("    now = utc_now()")
    lines.append(f"    row = {cls}(")
    for col in form_cols:
        field = col.get("javaField")
        lines.append(f'        {_field_attr(col)}=dto.get("{field}"),')
    lines.append("        create_by=oper,")
    lines.append("        update_by=oper,")
    lines.append("        create_time=now,")
    lines.append("        update_time=now,")
    lines.append("    )")
    lines.append("    db.add(row)")
    lines.append("    await db.flush()")
    lines.append("")
    lines.append("")
    # 修改
    lines.append("# 修改（update_time 显式控制）")
    lines.append("async def update(db, dto: dict, oper: str) -> None:")
    lines.append(f'    {pk_field} = dto["{pk_field}"]')
    lines.append(f"    row = (await db.execute(select({cls}).where({cls}.{pk_column} == {pk_field}))).scalar_one_or_none()")
    lines.append("    if not row:")
    lines.append(f'        raise ApiException("{ctx["functionName"]}不存在")')
    for col in form_cols:
        field = col.get("javaField")
        attr = _field_attr(col)
        lines.append(f'    if dto.get("{field}") is not None:')
        lines.append(f'        row.{attr} = dto["{field}"]')
    lines.append("    row.update_by = oper")
    lines.append("    row.update_time = utc_now()")
    lines.append("    await db.flush()")
    lines.append("")
    lines.append("")
    # 删除
    lines.append("# 按 id 数组删除")
    lines.append("async def remove(db, ids: list[int]) -> None:")
    lines.append("    if not ids:")
    lines.append("        return")
    lines.append(f"    await db.execute(delete({cls}).where({cls}.{pk_column}.in_(ids)))")
    lines.append("")
    return "\n".join(lines)


# 列对应的 entity 属性名（snake_case，对齐 entity mapped_column 属性命名）
def _field_attr(col: dict) -> str:
    # entity 属性名用 javaField（camelCase 转 snake 对齐 column_name）；这里直接用 column_name 转 attr
    column_name = col.get("columnName") or ""
    return column_name if column_name else to_camel_case(col.get("javaField") or "")


# ========== Python router（仿 config_router.py 范式）==========
def render_router(table: dict, columns: list[dict]) -> str:
    ctx = _build_ctx(table, columns)
    cls = ctx["className"]
    biz = ctx["businessName"]
    route = ctx["routePath"]
    perm = ctx["perm"]
    pk_field = ctx["pkField"]
    query_cols = [c for c in columns if c.get("isQuery") == "1" and c.get("isPk") != "1"]
    lines: list[str] = []
    lines.append(f"# {ctx['functionName']}路由（仿 config_router.py 范式，路径 /{route}）")
    lines.append("# 静态路径 list 必须声明在 /{id} 之前，避免被路径参数吞掉")
    lines.append("from typing import Optional")
    lines.append("")
    lines.append("from fastapi import APIRouter, Depends")
    lines.append("from sqlalchemy.ext.asyncio import AsyncSession")
    lines.append("")
    lines.append("from app.common.deps import require_perm")
    lines.append("from app.core.response import ok, ok_data, ok_page")
    lines.append("from app.db.session import get_db")
    lines.append(f"from . import {biz}_service")
    lines.append(f"from .{biz}_dto import {cls}SaveDto")
    lines.append("")
    lines.append("router = APIRouter()")
    lines.append("")
    lines.append("")
    # 列表
    lines.append("# 分页查询")
    lines.append(f'@router.get("/{route}/list", dependencies=[Depends(require_perm("{perm}:query"))])')
    lines.append("async def list_page(")
    lines.append("    db: AsyncSession = Depends(get_db),")
    lines.append("    pageNum: Optional[int] = None,")
    lines.append("    pageSize: Optional[int] = None,")
    for col in query_cols:
        py_type = java_to_py_type(col.get("javaType"))
        lines.append(f"    {col.get('javaField')}: Optional[{py_type}] = None,")
    lines.append("):")
    lines.append("    query = {")
    lines.append('        "pageNum": pageNum,')
    lines.append('        "pageSize": pageSize,')
    for col in query_cols:
        field = col.get("javaField")
        lines.append(f'        "{field}": {field},')
    lines.append("    }")
    lines.append(f"    rows, total = await {biz}_service.list_page(db, query)")
    lines.append("    return ok_page(rows, total)")
    lines.append("")
    lines.append("")
    # 单条
    lines.append("# 通过 id 查询")
    lines.append(f'@router.get("/{route}/{{{pk_field}}}", dependencies=[Depends(require_perm("{perm}:query"))])')
    lines.append(f"async def one({pk_field}: int, db: AsyncSession = Depends(get_db)):")
    lines.append(f"    return ok_data(await {biz}_service.get_by_id(db, {pk_field}))")
    lines.append("")
    lines.append("")
    # 新增
    lines.append("# 新增")
    lines.append(f'@router.post("/{route}")')
    lines.append(f"async def add(")
    lines.append(f"    body: {cls}SaveDto,")
    lines.append(f'    user: dict = Depends(require_perm("{perm}:add")),')
    lines.append("    db: AsyncSession = Depends(get_db),")
    lines.append("):")
    lines.append('    # TODO 操作人 userName，可参考 config_router._oper_name')
    lines.append(f'    await {biz}_service.create(db, body.model_dump(), "")')
    lines.append("    return ok()")
    lines.append("")
    lines.append("")
    # 修改
    lines.append("# 修改")
    lines.append(f'@router.put("/{route}")')
    lines.append(f"async def update(")
    lines.append(f"    body: {cls}SaveDto,")
    lines.append(f'    user: dict = Depends(require_perm("{perm}:edit")),')
    lines.append("    db: AsyncSession = Depends(get_db),")
    lines.append("):")
    lines.append(f'    await {biz}_service.update(db, body.model_dump(), "")')
    lines.append("    return ok()")
    lines.append("")
    lines.append("")
    # 删除
    lines.append("# 删除（ids 逗号分隔）")
    lines.append(f'@router.delete("/{route}/{{ids}}", dependencies=[Depends(require_perm("{perm}:remove"))])')
    lines.append("async def delete(ids: str, db: AsyncSession = Depends(get_db)):")
    lines.append('    id_list = [int(x) for x in ids.split(",") if x]')
    lines.append(f"    await {biz}_service.remove(db, id_list)")
    lines.append("    return ok()")
    lines.append("")
    return "\n".join(lines)


# ========== 前端 api.js ==========
def render_api(table: dict, columns: list[dict]) -> str:
    ctx = _build_ctx(table, columns)
    cap = ctx["className"]
    route = ctx["routePath"]
    lines: list[str] = []
    lines.append("import request from '@/utils/request'")
    lines.append("")
    lines.append(f"// {ctx['functionName']}")
    lines.append(f"export const list{cap}Api = (params) => request({{ url: '/{route}/list', method: 'get', params }})")
    lines.append("export const get" + cap + "Api = (id) => request({ url: `/" + route + "/${id}`, method: 'get' })")
    lines.append(f"export const create{cap}Api = (data) => request({{ url: '/{route}', method: 'post', data }})")
    lines.append(f"export const update{cap}Api = (data) => request({{ url: '/{route}', method: 'put', data }})")
    lines.append("export const delete" + cap + "Api = (ids) => request({ url: `/" + route + "/${ids}`, method: 'delete' })")
    lines.append("")
    return "\n".join(lines)


# ========== 前端 Vue 页面（Element Plus + script setup）==========
def render_vue(table: dict, columns: list[dict]) -> str:
    ctx = _build_ctx(table, columns)
    cap = ctx["className"]
    perm = ctx["perm"]
    pk_field = ctx["pkField"]
    query_cols = [c for c in columns if c.get("isQuery") == "1" and c.get("isPk") != "1"]
    list_cols = [c for c in columns if c.get("isList") == "1" and c.get("isPk") != "1"]
    form_cols = [c for c in columns if (c.get("isInsert") == "1" or c.get("isEdit") == "1") and c.get("isPk") != "1"]
    line: list[str] = []
    line.append("<template>")
    line.append('  <div class="app-container">')
    # 搜索
    line.append('    <el-form :model="queryParams" ref="queryRef" :inline="true" v-show="showSearch">')
    for col in query_cols:
        cm = _safe(col.get("columnComment"))
        line.append(f'      <el-form-item label="{cm}" prop="{col.get("javaField")}">')
        line.append(
            f'        <el-input v-model="queryParams.{col.get("javaField")}" placeholder="请输入{cm}" clearable @keyup.enter="handleQuery" />'
        )
        line.append("      </el-form-item>")
    line.append("      <el-form-item>")
    line.append('        <el-button type="primary" icon="Search" @click="handleQuery">搜索</el-button>')
    line.append('        <el-button icon="Refresh" @click="resetQuery">重置</el-button>')
    line.append("      </el-form-item>")
    line.append("    </el-form>")
    # 操作栏
    line.append('    <el-row :gutter="10" class="mb8">')
    line.append(
        f'      <el-col :span="1.5"><el-button type="primary" plain icon="Plus" @click="handleAdd" v-hasPermi="[\'{perm}:add\']">新增</el-button></el-col>'
    )
    line.append(
        f'      <el-col :span="1.5"><el-button type="danger" plain icon="Delete" :disabled="!ids.length" @click="handleDelete()" v-hasPermi="[\'{perm}:remove\']">删除</el-button></el-col>'
    )
    line.append("    </el-row>")
    # 表格
    line.append('    <el-table v-loading="loading" :data="list" @selection-change="handleSelectionChange">')
    line.append('      <el-table-column type="selection" width="55" align="center" />')
    for col in list_cols:
        line.append(
            f'      <el-table-column label="{_safe(col.get("columnComment"))}" align="center" prop="{col.get("javaField")}" />'
        )
    line.append('      <el-table-column label="操作" align="center" width="160">')
    line.append('        <template #default="scope">')
    line.append(
        f'          <el-button link type="primary" icon="Edit" @click="handleUpdate(scope.row)" v-hasPermi="[\'{perm}:edit\']">修改</el-button>'
    )
    line.append(
        f'          <el-button link type="primary" icon="Delete" @click="handleDelete(scope.row)" v-hasPermi="[\'{perm}:remove\']">删除</el-button>'
    )
    line.append("        </template>")
    line.append("      </el-table-column>")
    line.append("    </el-table>")
    line.append(
        '    <pagination v-show="total > 0" :total="total" v-model:page="queryParams.pageNum" v-model:limit="queryParams.pageSize" @pagination="getList" />'
    )
    # 弹窗
    line.append('    <el-dialog :title="title" v-model="open" width="500px" append-to-body>')
    line.append('      <el-form ref="formRef" :model="form" :rules="rules" label-width="100px">')
    for col in form_cols:
        cm = _safe(col.get("columnComment"))
        line.append(f'        <el-form-item label="{cm}" prop="{col.get("javaField")}">')
        if col.get("htmlType") == "textarea":
            line.append(
                f'          <el-input v-model="form.{col.get("javaField")}" type="textarea" placeholder="请输入{cm}" />'
            )
        else:
            line.append(
                f'          <el-input v-model="form.{col.get("javaField")}" placeholder="请输入{cm}" />'
            )
        line.append("        </el-form-item>")
    line.append("      </el-form>")
    line.append("      <template #footer>")
    line.append('        <el-button type="primary" @click="submitForm">确 定</el-button>')
    line.append('        <el-button @click="cancel">取 消</el-button>')
    line.append("      </template>")
    line.append("    </el-dialog>")
    line.append("  </div>")
    line.append("</template>")
    line.append("")
    # script setup
    line.append("<script setup>")
    line.append("import { ref, getCurrentInstance } from 'vue'")
    line.append(
        f"import {{ list{cap}Api, get{cap}Api, create{cap}Api, update{cap}Api, delete{cap}Api }} from './api'"
    )
    line.append("")
    line.append("const { proxy } = getCurrentInstance()")
    line.append("const list = ref([])")
    line.append("const open = ref(false)")
    line.append("const loading = ref(true)")
    line.append("const showSearch = ref(true)")
    line.append("const ids = ref([])")
    line.append("const total = ref(0)")
    line.append("const title = ref('')")
    q_init = ", ".join(f"{c.get('javaField')}: undefined" for c in query_cols)
    line.append(f"const queryParams = ref({{ pageNum: 1, pageSize: 10{', ' + q_init if q_init else ''} }})")
    line.append("const form = ref({})")
    line.append("const formRef = ref()")
    line.append("const queryRef = ref()")
    line.append("const rules = {}")
    line.append("")
    line.append("const getList = () => {")
    line.append("  loading.value = true")
    line.append(f"  list{cap}Api(queryParams.value).then((response) => {{")
    line.append("    list.value = response.rows")
    line.append("    total.value = response.total")
    line.append("    loading.value = false")
    line.append("  })")
    line.append("}")
    line.append("const handleQuery = () => { queryParams.value.pageNum = 1; getList() }")
    line.append("const resetQuery = () => { proxy.resetForm('queryRef'); handleQuery() }")
    line.append(
        f"const handleSelectionChange = (selection) => {{ ids.value = selection.map((item) => item.{pk_field}) }}"
    )
    line.append("const reset = () => { form.value = {}; proxy.resetForm('formRef') }")
    line.append("const cancel = () => { open.value = false; reset() }")
    line.append(
        f"const handleAdd = () => {{ reset(); open.value = true; title.value = '新增{ctx['functionName']}' }}"
    )
    line.append("const handleUpdate = (row) => {")
    line.append("  reset()")
    line.append(
        f"  get{cap}Api(row.{pk_field}).then((response) => {{ form.value = response.data; open.value = true; title.value = '修改{ctx['functionName']}' }})"
    )
    line.append("}")
    line.append("const submitForm = () => {")
    line.append("  formRef.value.validate((valid) => {")
    line.append("    if (!valid) return")
    line.append(f"    const action = form.value.{pk_field} ? update{cap}Api : create{cap}Api")
    line.append("    action(form.value).then(() => {")
    line.append(f"      proxy.$modal.msgSuccess(form.value.{pk_field} ? '修改成功' : '新增成功')")
    line.append("      open.value = false")
    line.append("      getList()")
    line.append("    })")
    line.append("  })")
    line.append("}")
    line.append("const handleDelete = (row) => {")
    line.append(f"  const delIds = row ? [row.{pk_field}] : ids.value")
    line.append(f"  proxy.$modal.confirm('确认删除选中的{ctx['functionName']}？').then(() => {{")
    line.append(f"    return delete{cap}Api(delIds.join(','))")
    line.append("  }).then(() => { getList(); proxy.$modal.msgSuccess('删除成功') }).catch(() => {})")
    line.append("}")
    line.append("")
    line.append("getList()")
    line.append("</script>")
    line.append("")
    return "\n".join(line)


# ========== 菜单 SQL ==========
def render_sql(table: dict, columns: list[dict]) -> str:
    ctx = _build_ctx(table, columns)
    parent = table.get("parentMenuId") or 0
    fn = ctx["functionName"]
    perm = ctx["perm"]
    biz = ctx["businessName"]
    module = ctx["moduleName"]
    line: list[str] = []
    line.append(f"-- {fn} 菜单与按钮权限（菜单ID 请按本项目实际取值调整，避免冲突）")
    line.append("-- 目录/菜单(C)：path 用业务名，component 指向 views 下页面")
    line.append("INSERT INTO `sys_menu` (`menu_name`, `parent_menu_id`, `order_num`, `path`, `component`, `menu_type`, `perms`, `icon`)")
    line.append(
        f"VALUES ('{fn}', {parent}, 1, '{biz}', '{module}/{biz}/index', 'C', '{perm}:list', '#');"
    )
    line.append("-- 按钮权限(F)：parent_menu_id 改成上面新建菜单的 menu_id")
    line.append("-- INSERT INTO `sys_menu` (`menu_name`,`parent_menu_id`,`order_num`,`menu_type`,`perms`) VALUES")
    line.append(f"--   ('{fn}查询', @menuId, 1, 'F', '{perm}:query'),")
    line.append(f"--   ('{fn}新增', @menuId, 2, 'F', '{perm}:add'),")
    line.append(f"--   ('{fn}修改', @menuId, 3, 'F', '{perm}:edit'),")
    line.append(f"--   ('{fn}删除', @menuId, 4, 'F', '{perm}:remove');")
    line.append("")
    return "\n".join(line)


# 生成全部产物：返回 { 相对路径: 源码 }
def render_all(table: dict, columns: list[dict]) -> dict:
    ctx = _build_ctx(table, columns)
    base = f"servers_ref/server_py/{ctx['moduleName']}/{ctx['businessName']}"
    biz = ctx["businessName"]
    return {
        f"{base}/{biz}_entities.py": render_entity(table, columns),
        f"{base}/{biz}_dto.py": render_dto(table, columns),
        f"{base}/{biz}_service.py": render_service(table, columns),
        f"{base}/{biz}_router.py": render_router(table, columns),
        f"ui/views/{ctx['moduleName']}/{biz}/index.vue": render_vue(table, columns),
        f"ui/views/{ctx['moduleName']}/{biz}/api.js": render_api(table, columns),
        f"sql/{biz}_menu.sql": render_sql(table, columns),
    }
