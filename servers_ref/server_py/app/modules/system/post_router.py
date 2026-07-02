# 岗位路由（对齐 NestJS PostController）；路径相对 /system/post，统一挂到 /api-py 前缀
from typing import Optional

from fastapi import APIRouter, Depends, Form
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user, repeat_submit, require_perm
from app.common.excel import build_xlsx, xlsx_response
from app.common.oper_log import oper_log
from app.core.redis_keys import AdminKeys
from app.core.response import ok, ok_data, ok_page
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.system import post_service
from app.modules.system.post_dto import PostCreateDto, PostListDto, PostUpdateDto

router = APIRouter()


# 取操作人用户名（对齐 UserInfoPipe 读 USER_USERNAME_KEY）
async def _oper_name(user_id: int) -> str:
    return await redis.get(AdminKeys.name(user_id)) or ""


# 分页查询岗位列表
@router.get("/list")
async def list_post(query: PostListDto = Depends(), db: AsyncSession = Depends(get_db),
                    user: dict = Depends(require_perm("system:post:query"))):
    rows, total = await post_service.list_post(db, query.model_dump(exclude_none=True))
    return ok_page(rows, total)


# 导出岗位为 xlsx（不分页取全量；状态 0=正常 1=停用）
# 前端 download() 走 form-urlencoded 体，过滤项用 Form 读取（与 NestJS @Body 等价；不能用 JSON Pydantic body，否则 422）；列名对齐 Post @Excel
@router.post("/export", dependencies=[Depends(oper_log("岗位管理", "6")), Depends(repeat_submit())])
async def export_post(
    db: AsyncSession = Depends(get_db),
    user: dict = Depends(require_perm("system:post:export")),
    postCode: Optional[str] = Form(None),
    postName: Optional[str] = Form(None),
    status: Optional[str] = Form(None),
):
    filters = {"postCode": postCode, "postName": postName, "status": status}
    rows, _ = await post_service.list_post(db, filters)
    excel_headers = ["岗位ID", "岗位编码", "岗位名称", "显示顺序", "状态"]
    data = [
        [r["postId"], r["postCode"], r["postName"], r["postSort"], "正常" if r["status"] == "0" else "停用"]
        for r in rows
    ]
    return xlsx_response(build_xlsx(excel_headers, data), "post.xlsx")


# 新增岗位
@router.post("", dependencies=[Depends(oper_log("岗位管理", "2"))])
async def add_post(dto: PostCreateDto, db: AsyncSession = Depends(get_db),
                   user: dict = Depends(require_perm("system:post:add")),
                   _: None = Depends(repeat_submit())):
    await post_service.create(db, dto.model_dump(), await _oper_name(user["userId"]))
    return ok()


# 修改岗位
@router.put("", dependencies=[Depends(oper_log("岗位管理", "3"))])
async def update_post(dto: PostUpdateDto, db: AsyncSession = Depends(get_db),
                      user: dict = Depends(require_perm("system:post:edit")),
                      _: None = Depends(repeat_submit())):
    await post_service.update_post(db, dto.model_dump(), await _oper_name(user["userId"]))
    return ok()


# 通过 id 查询岗位
@router.get("/{post_id}")
async def get_post(post_id: int, db: AsyncSession = Depends(get_db),
                   user: dict = Depends(require_perm("system:post:query"))):
    return ok_data(await post_service.get_by_id(db, post_id))


# 删除岗位（postIds 逗号分隔）
@router.delete("/{post_ids}", dependencies=[Depends(oper_log("岗位管理", "4"))])
async def delete_post(post_ids: str, db: AsyncSession = Depends(get_db),
                      user: dict = Depends(require_perm("system:post:remove"))):
    ids = [int(x) for x in post_ids.split(",") if x]
    await post_service.remove(db, ids)
    return ok()
