# 菜单管理路由（对齐 NestJS MenuController，路径绝对 /system/menu）
# 静态/具名路径 list、list/exclude、treeselect、roleMenuTreeselect 必须声明在 /{menuId} 之前，避免被路径参数吞掉
# 权限串逐字照 Go routes（treeselect/roleMenuTreeselect 也带 system:menu:query）
from typing import Optional

from fastapi import APIRouter, Depends
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import repeat_submit, require_perm
from app.common.oper_log import oper_log
from app.core.redis_keys import AdminKeys
from app.core.response import ApiException, ok, ok_data
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.system import menu_service
from app.modules.system.menu_dto import MenuSaveDto

router = APIRouter()


# 取操作人 userName（登录时缓存在 admin:userName:token:{userId}，对齐 NestJS UserInfoPipe）
async def _oper_name(user: dict) -> str:
    name = await redis.get(AdminKeys.name(user["userId"]))
    return name or ""


# 菜单列表（非分页，menuName 模糊 + status 精确；DataObj.create -> ok_data）
@router.get("/system/menu/list", dependencies=[Depends(require_perm("system:menu:query"))])
async def list_menu(
    db: AsyncSession = Depends(get_db),
    menuName: Optional[str] = None,
    status: Optional[str] = None,
):
    query = {"menuName": menuName, "status": status}
    return ok_data(await menu_service.list_menu(db, query))


# 查询除自身及子树外的菜单（编辑上级下拉用；DataObj.create -> ok_data）
@router.get("/system/menu/list/exclude/{menuId}", dependencies=[Depends(require_perm("system:menu:query"))])
async def out_list(menuId: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await menu_service.out_list(db, menuId))


# 菜单树（下拉选择，{id,label,children}；DataObj.create -> ok_data）
@router.get("/system/menu/treeselect", dependencies=[Depends(require_perm("system:menu:query"))])
async def treeselect(db: AsyncSession = Depends(get_db)):
    return ok_data(await menu_service.treeselect(db))


# 角色已选菜单树（{checkedKeys, menus}，普通对象经 AjaxResult.success 平铺 -> ok）
@router.get("/system/menu/roleMenuTreeselect/{roleId}", dependencies=[Depends(require_perm("system:menu:query"))])
async def role_menu_treeselect(roleId: int, db: AsyncSession = Depends(get_db)):
    menus = await menu_service.treeselect(db)
    checked_keys = await menu_service.get_checked_keys(db, roleId)
    return ok({"checkedKeys": checked_keys, "menus": menus})


# 通过 id 查单条原始菜单（DataObj.create -> ok_data）
@router.get("/system/menu/{menuId}", dependencies=[Depends(require_perm("system:menu:query"))])
async def one(menuId: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await menu_service.find_raw_by_id(db, menuId))


# 新增菜单（算 mpath）
@router.post("/system/menu", dependencies=[Depends(oper_log("菜单管理", "2")), Depends(repeat_submit())])
async def add(
    body: MenuSaveDto,
    user: dict = Depends(require_perm("system:menu:add")),
    db: AsyncSession = Depends(get_db),
):
    await menu_service.create(db, body.model_dump(), await _oper_name(user))
    return ok()


# 修改菜单
@router.put("/system/menu", dependencies=[Depends(oper_log("菜单管理", "3")), Depends(repeat_submit())])
async def update(
    body: MenuSaveDto,
    user: dict = Depends(require_perm("system:menu:edit")),
    db: AsyncSession = Depends(get_db),
):
    await menu_service.update(db, body.model_dump(), await _oper_name(user))
    return ok()


# 删除菜单（有子菜单禁删）
@router.delete("/system/menu/{menuId}", dependencies=[Depends(require_perm("system:menu:remove")), Depends(oper_log("菜单管理", "4"))])
async def delete(menuId: int, db: AsyncSession = Depends(get_db)):
    childs = await menu_service.find_childs_by_parent_id(db, menuId)
    if childs:
        raise ApiException("该菜单下还存在其他菜单，无法删除")
    await menu_service.remove(db, menuId)
    return ok()
