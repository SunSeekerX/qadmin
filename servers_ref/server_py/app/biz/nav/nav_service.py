# nav 导航服务（对齐 NestJS NavService）；biz_nav_* 为全局表无租户隔离
# 表间关联全部由程序代码完成，不建外键
import asyncio
import urllib.error
import urllib.parse
import urllib.request

from sqlalchemy import delete, func, select

from app.core.response import ApiException
from app.libs import utc_now
from app.log import get_logger

from app.biz.nav.nav_entities import NavCategory, NavWebsite

logger = get_logger("nav")


# 分类行转 dict（字段平铺，对齐 NestJS 直接返回实体 + CategoryResponse）
def _category_to_dict(row: NavCategory) -> dict:
    return {
        "id": row.id,
        "name": row.name,
        "sort": row.sort,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 网站行转 dict（字段平铺，对齐 NestJS 直接返回实体 + WebsiteResponse，categoryId camelCase）
def _website_to_dict(row: NavWebsite) -> dict:
    return {
        "id": row.id,
        "name": row.name,
        "description": row.description,
        "url": row.url,
        "color": row.color,
        "sort": row.sort,
        "categoryId": row.category_id,
        "createBy": row.create_by,
        "createTime": row.create_time,
        "updateBy": row.update_by,
        "updateTime": row.update_time,
        "remark": row.remark,
    }


# 取分页 skip/take（对齐 PaginationPipe：pageNum 存在时 (pageNum-1)*pageSize，否则 0；take 为 pageSize ?? 0）
def _skip_take(page_num: int | None, page_size: int | None) -> tuple[int, int]:
    take = page_size if page_size is not None else 0
    skip = (page_num - 1) * page_size if page_num else 0
    return skip, take


# ========== 分类 ==========


# 全部分类（按 sort 升序，对齐 getCategories）
async def get_categories(db) -> list[dict]:
    rows = (await db.execute(select(NavCategory).order_by(NavCategory.sort.asc()))).scalars().all()
    return [_category_to_dict(row) for row in rows]


# 分页分类（sort 升序、createTime 升序，对齐 getCategoriesPaging）
async def get_categories_paging(db, page_num: int | None, page_size: int | None) -> tuple[list[dict], int]:
    skip, take = _skip_take(page_num, page_size)
    base = select(NavCategory)
    total = (await db.execute(select(func.count()).select_from(base.subquery()))).scalar_one()
    stmt = base.order_by(NavCategory.sort.asc(), NavCategory.create_time.asc()).offset(skip).limit(take)
    rows = (await db.execute(stmt)).scalars().all()
    return [_category_to_dict(row) for row in rows], total


# 取分类实体（不存在抛错，对齐 getCategoryById NotFoundException）
async def _get_category_row(db, category_id: int) -> NavCategory:
    row = (await db.execute(select(NavCategory).where(NavCategory.id == category_id))).scalar_one_or_none()
    if not row:
        raise ApiException(f"分类ID {category_id} 不存在")
    return row


# 分类详情
async def get_category_by_id(db, category_id: int) -> dict:
    return _category_to_dict(await _get_category_row(db, category_id))


# 创建分类（sort 缺省为 0，时间显式控制，version 置 0）
async def create_category(db, dto: dict) -> dict:
    now = utc_now()
    row = NavCategory(
        name=dto["name"],
        sort=dto.get("sort") or 0,
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.flush()
    return _category_to_dict(row)


# 更新分类（合并传入字段，update_time 显式控制；对齐 Object.assign）
async def update_category(db, category_id: int, dto: dict) -> dict:
    row = await _get_category_row(db, category_id)
    if dto.get("name") is not None:
        row.name = dto["name"]
    if dto.get("sort") is not None:
        row.sort = dto["sort"]
    row.update_time = utc_now()
    await db.flush()
    return _category_to_dict(row)


# 删除分类（先删该分类下全部网站，再删分类；对齐 deleteCategory）
async def delete_category(db, category_id: int) -> dict:
    await _get_category_row(db, category_id)
    await db.execute(delete(NavWebsite).where(NavWebsite.category_id == category_id))
    await db.execute(delete(NavCategory).where(NavCategory.id == category_id))
    return {"success": True}


# 批量删除分类及其网站（对齐 deleteCategoryByIds）
async def delete_categories(db, ids: list[int]) -> dict:
    if not ids:
        return {"success": True}
    await db.execute(delete(NavWebsite).where(NavWebsite.category_id.in_(ids)))
    await db.execute(delete(NavCategory).where(NavCategory.id.in_(ids)))
    return {"success": True}


# ========== 网站 ==========


# 全部网站（按 sort 升序，对齐 getWebsites）
async def get_websites(db) -> list[dict]:
    rows = (await db.execute(select(NavWebsite).order_by(NavWebsite.sort.asc()))).scalars().all()
    return [_website_to_dict(row) for row in rows]


# 取网站实体（不存在抛错，对齐 getWebsiteById NotFoundException）
async def _get_website_row(db, website_id: int) -> NavWebsite:
    row = (await db.execute(select(NavWebsite).where(NavWebsite.id == website_id))).scalar_one_or_none()
    if not row:
        raise ApiException(f"网站ID {website_id} 不存在")
    return row


# 网站详情
async def get_website_by_id(db, website_id: int) -> dict:
    return _website_to_dict(await _get_website_row(db, website_id))


# 某分类下全部网站（按 sort 升序，对齐 getWebsitesByCategory）
async def get_websites_by_category(db, category_id: int) -> list[dict]:
    stmt = select(NavWebsite).where(NavWebsite.category_id == category_id).order_by(NavWebsite.sort.asc())
    rows = (await db.execute(stmt)).scalars().all()
    return [_website_to_dict(row) for row in rows]


# 某分类下网站分页（sort 升序、createTime 升序，对齐 getWebsitesByCategoryPaging）
async def get_websites_by_category_paging(
    db, category_id: int, page_num: int | None, page_size: int | None
) -> tuple[list[dict], int]:
    skip, take = _skip_take(page_num, page_size)
    base = select(NavWebsite).where(NavWebsite.category_id == category_id)
    total = (await db.execute(select(func.count()).select_from(base.subquery()))).scalar_one()
    stmt = base.order_by(NavWebsite.sort.asc(), NavWebsite.create_time.asc()).offset(skip).limit(take)
    rows = (await db.execute(stmt)).scalars().all()
    return [_website_to_dict(row) for row in rows], total


# 创建网站（先校验分类存在，sort 缺省 0，时间显式控制，version 置 0；对齐 createWebsite）
async def create_website(db, dto: dict) -> dict:
    await _get_category_row(db, dto["categoryId"])
    now = utc_now()
    row = NavWebsite(
        name=dto["name"],
        description=dto.get("description") or "",
        url=dto["url"],
        color=dto.get("color"),
        sort=dto.get("sort") or 0,
        category_id=dto["categoryId"],
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.flush()
    return _website_to_dict(row)


# 更新网站（传 categoryId 时先校验新分类存在，合并字段，update_time 显式控制；对齐 updateWebsite）
async def update_website(db, website_id: int, dto: dict) -> dict:
    row = await _get_website_row(db, website_id)
    if dto.get("categoryId"):
        await _get_category_row(db, dto["categoryId"])
    if dto.get("name") is not None:
        row.name = dto["name"]
    if dto.get("description") is not None:
        row.description = dto["description"]
    if dto.get("url") is not None:
        row.url = dto["url"]
    if dto.get("color") is not None:
        row.color = dto["color"]
    if dto.get("sort") is not None:
        row.sort = dto["sort"]
    if dto.get("categoryId") is not None:
        row.category_id = dto["categoryId"]
    if dto.get("remark") is not None:
        row.remark = dto["remark"]
    row.update_time = utc_now()
    await db.flush()
    return _website_to_dict(row)


# 删除网站（先确保存在；对齐 deleteWebsiteById）
async def delete_website(db, website_id: int) -> dict:
    await _get_website_row(db, website_id)
    await db.execute(delete(NavWebsite).where(NavWebsite.id == website_id))
    return {"success": True}


# 批量删除网站（对齐 deleteWebsiteByIds）
async def delete_websites(db, ids: list[int]) -> dict:
    if not ids:
        return {"success": True}
    await db.execute(delete(NavWebsite).where(NavWebsite.id.in_(ids)))
    return {"success": True}


# 更新排序（type 为 category/website，update_time 显式控制；对齐 updateSort）
async def update_sort(db, sort_type: str, target_id: int, sort: int) -> dict:
    if sort_type == "category":
        row = (await db.execute(select(NavCategory).where(NavCategory.id == target_id))).scalar_one_or_none()
    else:
        row = (await db.execute(select(NavWebsite).where(NavWebsite.id == target_id))).scalar_one_or_none()
    if row is not None:
        row.sort = sort
        row.update_time = utc_now()
        await db.flush()
    return {"success": True}


# ========== 聚合 / 工具 ==========


# 完整导航数据（分类带 websites 列表，分类与网站均按 sort 升序；对齐 getFullNavData）
async def get_full_nav_data(db) -> list[dict]:
    categories = await get_categories(db)
    websites = await get_websites(db)
    result = []
    for category in categories:
        items = [
            {
                "id": website["id"],
                "name": website["name"],
                "description": website["description"],
                "url": website["url"],
                "color": website["color"],
                "sort": website["sort"],
            }
            for website in websites
            if website["categoryId"] == category["id"]
        ]
        items.sort(key=lambda item: item["sort"])
        result.append(
            {
                "id": category["id"],
                "name": category["name"],
                "sort": category["sort"],
                "items": items,
            }
        )
    result.sort(key=lambda category: category["sort"])
    return result


# 同步发起 HEAD 请求判活（放线程池执行，避免阻塞事件循环；对齐 checkUrl fetch HEAD）
def _head_ok(url: str) -> bool:
    try:
        request = urllib.request.Request(url, method="HEAD")
        with urllib.request.urlopen(request, timeout=10) as response:
            return 200 <= response.status < 300
    except Exception as error:
        # 请求失败视为无效（URL 不可达属例行外部探测，warning 不带堆栈）后返回 False（对齐 catch return false）
        logger.warning(f"URL 可达性检查失败 url={url}: {error}")
        return False


# 检查 URL 是否有效（对齐 checkUrl，返回 bool）
async def check_url(url: str) -> bool:
    return await asyncio.to_thread(_head_ok, url)


# 取网站图标地址（解析域名拼 google favicon，解析失败返回空串；对齐 getFavicon）
async def get_favicon(url: str) -> str:
    try:
        domain = urllib.parse.urlparse(url).hostname
        if not domain:
            return ""
        return f"https://www.google.com/s2/favicons?domain={domain}&sz=64"
    except Exception:
        logger.exception(f"生成 favicon 失败 url={url}")
        return ""
