# 通用文件上传路由（对齐 NestJS UploadController，@Controller("common")）
# 落盘到 settings.upload_path 下 <YYYY-MM-DD>/<uuid>.<ext>，返回的 fileName 是带 /upload 前缀的可访问 URL 路径
# 与 NestJS/Go/Rust 同构：fileName 由服务端生成（NestJS 在 multer storage 里把 req.query.fileName 覆写为存储路径），
# 前端 FileUpload/ImageUpload 直接用 res.fileName 作为文件 URL（{name: res.fileName, url: res.fileName}）
# 2 端点均需登录，对齐 NestJS 无 @RequiresPermissions（仅 get_current_user）
import os
import uuid

from fastapi import APIRouter, Depends, File, Query, UploadFile

from app.common.deps import get_current_user
from app.core.config import settings
from app.core.response import ok, ok_data
from app.libs import utc_now


router = APIRouter()


# 文件无扩展名时从 mimetype 推导（对齐 Go ensure_extension / Rust 同名逻辑）
def _ext_from_mimetype(mimetype: str) -> str:
    subtype = (mimetype or "").split(";", 1)[0].split("/", 1)[-1].strip()
    mapping = {"jpeg": "jpg", "svg+xml": "svg", "plain": "txt", "octet-stream": "bin"}
    subtype = mapping.get(subtype, subtype)
    return f".{subtype}" if subtype else ""


# 落盘到 upload_path 下 <YYYY-MM-DD>/<uuid>.<ext>，返回带 /upload 前缀的 URL 路径（静态服务挂载点）
async def _save_file(file: UploadFile) -> str:
    date_dir = utc_now().strftime("%Y-%m-%d")
    original = file.filename or ""
    ext = os.path.splitext(original)[1]
    if not ext:
        ext = _ext_from_mimetype(file.content_type)
    stored_name = f"{uuid.uuid4().hex}{ext}"
    full = os.path.join(settings.upload_path, date_dir, stored_name)
    os.makedirs(os.path.dirname(full), exist_ok=True)
    content = await file.read()
    with open(full, "wb") as fp:
        fp.write(content)
    return f"/upload/{date_dir}/{stored_name}"


# 单文件上传（multipart 字段名 file）；返回平铺 {fileName, originalname, mimetype}
# fileName 为服务端存储 URL 路径（非客户端 query 入参，前端也不传 fileName）
@router.post("/common/upload")
async def upload_file(
    file: UploadFile = File(...),
    fileName: str = Query(None),
    user: dict = Depends(get_current_user),
):
    file_url = await _save_file(file)
    return ok({"fileName": file_url, "originalname": file.filename, "mimetype": file.content_type})


# 多文件上传（multipart 字段名 files）；返回 {code,msg,data:[...]}，每项 {fileName, originalname, mimetype}
# data 包裹对齐 Go(response.Ok 数组) / Rust(ApiResponse::success 数组)；NestJS 原版数组展开为索引键属"暂未处理"，不复刻
@router.post("/common/uploads")
async def upload_files(
    files: list[UploadFile] = File(...),
    user: dict = Depends(get_current_user),
):
    result = []
    for upload_item in files:
        file_url = await _save_file(upload_item)
        result.append(
            {
                "fileName": file_url,
                "originalname": upload_item.filename,
                "mimetype": upload_item.content_type,
            }
        )
    return ok_data(result)
