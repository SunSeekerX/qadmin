# Excel 读写工具（openpyxl，内存 BytesIO，不落盘）
# build_xlsx：headers 首行表头 + rows 数据行 -> xlsx 字节
# parse_xlsx：首行表头映射，返回 list[dict]（表头列名 -> 单元格值）
# 导出统一用 xlsx_response 返回二进制，不经响应壳（对齐 NestJS StreamableFile 不包 AjaxResult）
from io import BytesIO
from urllib.parse import quote

from fastapi import Response
from openpyxl import Workbook, load_workbook

# xlsx MIME（openxml spreadsheet）
XLSX_MEDIA_TYPE = "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"


# 构建 xlsx 字节：首行写表头，其后逐行写数据（None 单元格留空）
def build_xlsx(headers: list[str], rows: list[list]) -> bytes:
    wb = Workbook()
    ws = wb.active
    ws.title = "表格1"
    ws.append(headers)
    for row in rows:
        ws.append(row)
    buffer = BytesIO()
    wb.save(buffer)
    return buffer.getvalue()


# 解析 xlsx 字节：首行作表头，其余行按表头列名映射成 dict
def parse_xlsx(content: bytes) -> list[dict]:
    wb = load_workbook(BytesIO(content), read_only=True, data_only=True)
    ws = wb.active
    rows = ws.iter_rows(values_only=True)
    headers = next(rows, None)
    if not headers:
        return []
    header_names = [str(h) if h is not None else "" for h in headers]
    result: list[dict] = []
    for row in rows:
        # 整行空跳过（read_only 模式末尾可能出空行）
        if row is None or all(cell is None for cell in row):
            continue
        item = {header_names[index]: row[index] if index < len(row) else None for index in range(len(header_names))}
        result.append(item)
    return result


# 导出统一响应：二进制 xlsx + 附件下载头（filename 用 RFC5987 编码以支持中文名）
def xlsx_response(content: bytes, filename: str) -> Response:
    disposition = f"attachment; filename=\"{filename}\"; filename*=UTF-8''{quote(filename)}"
    return Response(content=content, media_type=XLSX_MEDIA_TYPE, headers={"Content-Disposition": disposition})
