# 敏感词路由（对齐 NestJS SensitiveWordController，路径绝对 /system/sensitive-word）
# 静态路径 list/test 必须声明在 /{id} 之前，避免被路径参数吞掉
from fastapi import APIRouter, Depends, Query
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user, require_perm
from app.common.oper_log import oper_log
from app.core.redis_keys import AdminKeys
from app.core.response import ok, ok_data, ok_page
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.system import sensitive_word_service
from app.modules.system.sensitive_word_dto import (
    SensitiveTestDto,
    SensitiveWordAddDto,
    SensitiveWordUpdateDto,
)

router = APIRouter()


# 取操作人 userName（登录时缓存在 admin:userName:token:{userId}，对齐 NestJS UserInfoPipe）
async def _oper_name(user_id: int) -> str:
    name = await redis.get(AdminKeys.name(user_id))
    return name or ""


# 分页查询敏感词（word 模糊 status 精确，对齐 NestJS list）
@router.get("/system/sensitive-word/list", dependencies=[Depends(require_perm("system:sensitive-word:query"))])
async def list_sensitive_word(
    db: AsyncSession = Depends(get_db),
    pageNum: int | None = Query(default=None),
    pageSize: int | None = Query(default=None),
    word: str | None = Query(default=None),
    status: str | None = Query(default=None),
):
    query = {"pageNum": pageNum, "pageSize": pageSize, "word": word, "status": status}
    rows, total = await sensitive_word_service.list_sensitive_word(db, query)
    return ok_page(rows, total)


# 检测文本是否含敏感词（仅需登录无权限串，对齐 NestJS test：返回 {valid,words,replaced}）
@router.post("/system/sensitive-word/test")
async def test(
    body: SensitiveTestDto,
    user: dict = Depends(get_current_user),
    db: AsyncSession = Depends(get_db),
):
    words = await sensitive_word_service.validate(db, body.text)
    replaced = await sensitive_word_service.replace(db, body.text)
    return ok_data({"valid": len(words) == 0, "words": words, "replaced": replaced})


# 敏感词详情（对齐 NestJS get，返回 {data:...}）
@router.get("/system/sensitive-word/{word_id}", dependencies=[Depends(require_perm("system:sensitive-word:query"))])
async def get_sensitive_word(word_id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await sensitive_word_service.find_by_id(db, word_id))


# 新增敏感词（写后重建 trie）
@router.post("/system/sensitive-word", dependencies=[Depends(oper_log("敏感词", "2"))])
async def add_sensitive_word(
    body: SensitiveWordAddDto,
    user: dict = Depends(require_perm("system:sensitive-word:add")),
    db: AsyncSession = Depends(get_db),
):
    await sensitive_word_service.add(db, body.model_dump(), await _oper_name(user["userId"]))
    await db.commit()
    return ok()


# 编辑敏感词（写后重建 trie）
@router.put("/system/sensitive-word", dependencies=[Depends(oper_log("敏感词", "3"))])
async def update_sensitive_word(
    body: SensitiveWordUpdateDto,
    user: dict = Depends(require_perm("system:sensitive-word:edit")),
    db: AsyncSession = Depends(get_db),
):
    await sensitive_word_service.update(db, body.model_dump(), await _oper_name(user["userId"]))
    await db.commit()
    return ok()


# 删除敏感词（ids 逗号分隔，写后重建 trie）
@router.delete(
    "/system/sensitive-word/{ids}",
    dependencies=[Depends(require_perm("system:sensitive-word:remove")), Depends(oper_log("敏感词", "4"))],
)
async def delete_sensitive_word(ids: str, db: AsyncSession = Depends(get_db)):
    id_list = [int(x) for x in ids.split(",") if x]
    await sensitive_word_service.remove(db, id_list)
    await db.commit()
    return ok()
