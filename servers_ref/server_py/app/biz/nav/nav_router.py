# nav 导航路由（对齐 NestJS NavController，路径相对 /nav）
# NestJS 该 Controller 仅类级 @ApiBearerAuth()（需登录），无任何 @RequiresPermissions；
# data 接口 @Public()（公开）；故管理端点用 get_current_user 仅校验登录，data 不鉴权（以 NestJS 为权威）
# 路由声明顺序：静态/更具体路径在前，路径参数在后，全动态的 {type}/{id}/sort 放最后，避免吞掉其他路径
from typing import Optional

from fastapi import APIRouter, Body, Depends, Query
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user
from app.core.response import ok, ok_data
from app.db.session import get_db

from app.biz.nav import nav_service
from app.biz.nav.nav_dto import (
    CreateCategoryDto,
    CreateWebsiteDto,
    UpdateCategoryDto,
    UpdateSortDto,
    UpdateWebsiteDto,
)

router = APIRouter()


# 获取前端展示的导航数据（公开，对齐 @Public() GET data）
@router.get("/nav/data")
async def get_nav_data(db: AsyncSession = Depends(get_db)):
    return ok_data(await nav_service.get_full_nav_data(db))


# 检查 URL 是否有效（静态路径，置于 categories/websites 动态段之前）
@router.get("/nav/check-url", dependencies=[Depends(get_current_user)])
async def check_url(url: str, db: AsyncSession = Depends(get_db)):
    return ok_data({"success": await nav_service.check_url(url)})


# 获取网站图标（返回字符串，对齐 getFavicon 直接返回 string）
@router.get("/nav/favicon", dependencies=[Depends(get_current_user)])
async def get_favicon(url: str):
    return await nav_service.get_favicon(url)


# 分页获取分类列表（DataObj.create({rows,total}) -> 包裹 data，非平铺 ok_page）
@router.get("/nav/categories", dependencies=[Depends(get_current_user)])
async def get_categories_paging(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
):
    rows, total = await nav_service.get_categories_paging(db, pageNum, pageSize)
    return ok_data({"rows": rows, "total": total})


# 创建分类
@router.post("/nav/categories", dependencies=[Depends(get_current_user)])
async def create_category(body: CreateCategoryDto, db: AsyncSession = Depends(get_db)):
    return ok_data(await nav_service.create_category(db, body.model_dump()))


# 批量删除分类（ids 通过 body 逗号分隔或数组传入，对齐 @Body ParseArrayPipe separator ','）
@router.delete("/nav/categories", dependencies=[Depends(get_current_user)])
async def bulk_delete_categories(ids: list[int] | str = Body(...), db: AsyncSession = Depends(get_db)):
    id_list = [int(x) for x in ids.split(",") if x] if isinstance(ids, str) else [int(x) for x in ids]
    # NestJS 控制器直接返回 {success:true}（非 DataObj），经 AjaxResult.success 平铺到顶层
    return ok(await nav_service.delete_categories(db, id_list))


# 分页获取分类下的网站列表（更具体路径，置于 categories/{categoryId}/websites 之前）
@router.get("/nav/categories/{categoryId}/websites/paging", dependencies=[Depends(get_current_user)])
async def get_websites_by_category_paging(
    categoryId: int,
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
):
    rows, total = await nav_service.get_websites_by_category_paging(db, categoryId, pageNum, pageSize)
    return ok_data({"rows": rows, "total": total})


# 获取分类下的网站列表
@router.get("/nav/categories/{categoryId}/websites", dependencies=[Depends(get_current_user)])
async def get_websites_by_category(categoryId: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await nav_service.get_websites_by_category(db, categoryId))


# 获取分类详情
@router.get("/nav/categories/{id}", dependencies=[Depends(get_current_user)])
async def get_category_by_id(id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await nav_service.get_category_by_id(db, id))


# 更新分类（body 为整体 Category，name/sort 可选合并）
@router.put("/nav/categories/{id}", dependencies=[Depends(get_current_user)])
async def update_category(id: int, body: UpdateCategoryDto, db: AsyncSession = Depends(get_db)):
    return ok_data(await nav_service.update_category(db, id, body.model_dump(exclude_unset=True)))


# 删除分类（连带删除其下网站）
@router.delete("/nav/categories/{id}", dependencies=[Depends(get_current_user)])
async def delete_category(id: int, db: AsyncSession = Depends(get_db)):
    # NestJS 控制器直接返回 {success:true}（非 DataObj），经 AjaxResult.success 平铺到顶层
    return ok(await nav_service.delete_category(db, id))


# 获取网站列表（全部）
@router.get("/nav/websites", dependencies=[Depends(get_current_user)])
async def get_websites(db: AsyncSession = Depends(get_db)):
    return ok_data(await nav_service.get_websites(db))


# 创建网站（先校验分类存在）
@router.post("/nav/websites", dependencies=[Depends(get_current_user)])
async def create_website(body: CreateWebsiteDto, db: AsyncSession = Depends(get_db)):
    return ok_data(await nav_service.create_website(db, body.model_dump()))


# 批量删除网站（ids 通过 body 逗号分隔或数组传入）
@router.delete("/nav/websites", dependencies=[Depends(get_current_user)])
async def bulk_delete_websites(ids: list[int] | str = Body(...), db: AsyncSession = Depends(get_db)):
    id_list = [int(x) for x in ids.split(",") if x] if isinstance(ids, str) else [int(x) for x in ids]
    # NestJS 控制器直接返回 {success:true}（非 DataObj），经 AjaxResult.success 平铺到顶层
    return ok(await nav_service.delete_websites(db, id_list))


# 获取网站详情
@router.get("/nav/websites/{id}", dependencies=[Depends(get_current_user)])
async def get_website_by_id(id: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await nav_service.get_website_by_id(db, id))


# 更新网站（传 categoryId 时校验新分类存在，合并字段）
@router.put("/nav/websites/{id}", dependencies=[Depends(get_current_user)])
async def update_website(id: int, body: UpdateWebsiteDto, db: AsyncSession = Depends(get_db)):
    return ok_data(await nav_service.update_website(db, id, body.model_dump(exclude_unset=True)))


# 删除网站
@router.delete("/nav/websites/{id}", dependencies=[Depends(get_current_user)])
async def delete_website(id: int, db: AsyncSession = Depends(get_db)):
    # NestJS 控制器直接返回 {success:true}（非 DataObj），经 AjaxResult.success 平铺到顶层
    return ok(await nav_service.delete_website(db, id))


# 更新排序（type 为 categories/websites，映射为 category/website；全动态路径放最后）
@router.put("/nav/{type}/{id}/sort", dependencies=[Depends(get_current_user)])
async def update_sort(type: str, id: int, body: UpdateSortDto, db: AsyncSession = Depends(get_db)):
    sort_type = "category" if type == "categories" else "website"
    # NestJS 控制器直接返回 {success:true}（非 DataObj），经 AjaxResult.success 平铺到顶层
    return ok(await nav_service.update_sort(db, sort_type, id, body.sort))
