# 国际化路由（对齐 NestJS I18nController，路径相对 /system/i18n）
# 3 个公开端点（无需登录）：langs / catalog/{lang} / t
# controller 返回 { data: ... } 经拦截器 -> ok_data
from fastapi import APIRouter, Query

from app.common import i18n
from app.core.response import ok_data

router = APIRouter()


# 支持的语言列表，公开
@router.get("/system/i18n/langs")
async def langs():
    return ok_data(i18n.supported_langs())


# 某语言的完整文案包，前端 i18n 拉取，公开
@router.get("/system/i18n/catalog/{lang}")
async def catalog(lang: str):
    return ok_data(i18n.get_catalog(lang))


# 翻译单个 key，公开
@router.get("/system/i18n/t")
async def translate(key: str = Query(...)):
    return ok_data(i18n.t(key))
