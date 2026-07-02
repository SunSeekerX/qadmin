# 菜单服务：P1 getInfo 权限 + getRouters 构树；P2 APPEND 全量 CRUD（对齐 NestJS MenuService）
import copy

from sqlalchemy import delete, func, select

from app.common.tree import handle_tree
from app.core.response import ApiException
from app.libs import utc_now
from app.modules.system.entities import Menu, Role, role_menus_menu


# 角色数组 -> 全部权限标识（admin 在上层走 *:*:* 旁路，这里给非 admin 用）
async def get_all_permissions_by_roles(db, role_ids: list[int]) -> list[str]:
    if not role_ids:
        return []
    rows = (await db.execute(
        select(Menu.perms)
        .join(role_menus_menu, Menu.menu_id == role_menus_menu.c.menu_id)
        .join(Role, Role.role_id == role_menus_menu.c.role_id)
        .where(Role.del_flag == "0", Role.status == "0", Role.role_id.in_(role_ids))
        .where(Menu.perms.isnot(None), Menu.perms != "")
        .distinct()
    )).all()
    return [r.perms for r in rows]


# 角色 -> 前端路由树（对齐 NestJS getMenuList + createRouterTree）
async def get_menu_list(db, is_admin: bool, role_ids: list[int]) -> list[dict]:
    cols = (
        Menu.menu_id, Menu.menu_name, Menu.order_num, Menu.status, Menu.perms, Menu.icon,
        Menu.component, Menu.menu_type, Menu.is_frame, Menu.is_cache, Menu.visible, Menu.path,
        Menu.query, Menu.parent_menu_id, Menu.mpath,
    )
    stmt = select(*cols).where(Menu.menu_type.in_(("M", "C")))
    if not is_admin and role_ids:
        stmt = (
            stmt.join(role_menus_menu, Menu.menu_id == role_menus_menu.c.menu_id)
            .join(Role, Role.role_id == role_menus_menu.c.role_id)
            .where(Role.del_flag == "0", Role.status == "0", Role.role_id.in_(role_ids))
        )
    stmt = stmt.order_by(Menu.order_num)
    rows = (await db.execute(stmt)).all()

    # 停用菜单 id 集合（任一祖先停用则该菜单不出现，对齐 not exists 子查询）
    disabled = {
        str(r.menu_id)
        for r in (await db.execute(select(Menu.menu_id).where(Menu.status == "1"))).all()
    }

    # 去重 + 过滤停用祖先
    seen: set[int] = set()
    menus: list[dict] = []
    for r in rows:
        if r.menu_id in seen:
            continue
        seen.add(r.menu_id)
        segments = {s for s in (r.mpath or "").split(".") if s}
        if segments & disabled:
            continue
        menus.append({
            "menuId": r.menu_id, "menuName": r.menu_name, "orderNum": r.order_num, "status": r.status,
            "perms": r.perms, "icon": r.icon, "component": r.component, "menuType": r.menu_type,
            "isFrame": r.is_frame, "isCache": r.is_cache, "visible": r.visible, "path": r.path or "",
            "query": r.query, "parentId": r.parent_menu_id or 0,
        })

    menu_tree_list: list[dict] = []
    for item in handle_tree(menus, id_key="menuId"):
        if item.get("parentId") == 0:
            if item.get("menuType") == "C":
                menu_tree_list.append({
                    "component": "Layout", "hidden": False, "path": "/", "visible": "0",
                    "children": [copy.deepcopy(item)],
                })
            else:
                item["path"] = "/" + (item.get("path") or "")
                menu_tree_list.append(item)
    return _create_router_tree(menu_tree_list)


def _first_to_upper(path_str: str) -> str:
    s = (path_str or "").replace("/", "", 1).strip()
    if s:
        low = s.lower()
        return low[:1].upper() + low[1:]
    return ""


def _create_router_tree(items: list[dict]) -> list[dict]:
    result: list[dict] = []
    for item in items:
        path = item.get("path") or ""
        menu_type = item.get("menuType")
        is_frame = item.get("isFrame")
        is_cache = item.get("isCache")
        router: dict = {}
        name = _first_to_upper(path)
        if name:
            router["name"] = name
        router["hidden"] = False if item.get("visible") == "0" else True
        if menu_type == "M" and is_frame == 1:
            router["redirect"] = "noRedirect"
        if menu_type == "M":
            router["component"] = "Layout" if "/" in path else "ParentView"
        else:
            router["component"] = item.get("component")
        if menu_type == "M":
            router["alwaysShow"] = True
        router["path"] = path
        router["meta"] = {
            "title": item.get("menuName"),
            "icon": item.get("icon"),
            "noCache": False if str(is_cache) == "0" else True,
            "link": item.get("component") if is_frame == 0 else None,
        }
        children = item.get("children")
        if children:
            router["children"] = _create_router_tree(children)
        result.append(router)
    return result


# ========== P2 CRUD（APPEND，对齐 NestJS MenuService）==========
# Menu 为全局表，不加 tenant_clause（对齐项目规则与 entities.Menu 继承 BaseEntity）


# 列表行 -> 平铺 dict（对齐 NestJS list/outList getRawMany 字段）
def _list_row_to_dict(row) -> dict:
    return {
        "menuId": row.menu_id,
        "createTime": row.create_time,
        "menuName": row.menu_name,
        "orderNum": row.order_num,
        "status": row.status,
        "perms": row.perms,
        "icon": row.icon,
        "component": row.component,
        "menuType": row.menu_type,
        "parentId": row.parent_menu_id or 0,
    }


# 菜单列表（menuName 模糊 + status 精确，orderNum、createTime 升序；对齐 NestJS list）
async def list_menu(db, query: dict) -> list[dict]:
    cols = (
        Menu.menu_id, Menu.create_time, Menu.menu_name, Menu.order_num, Menu.status,
        Menu.perms, Menu.icon, Menu.component, Menu.menu_type, Menu.parent_menu_id,
    )
    stmt = select(*cols)
    if query.get("menuName"):
        stmt = stmt.where(Menu.menu_name.like(f"%{query['menuName']}%"))
    if query.get("status"):
        stmt = stmt.where(Menu.status == query["status"])
    stmt = stmt.order_by(Menu.order_num.asc(), Menu.create_time.asc())
    rows = (await db.execute(stmt)).all()
    return [_list_row_to_dict(r) for r in rows]


# 查询除自身及其子树外的菜单（编辑上级下拉用；对齐 NestJS outList 的 mpath not like）
async def out_list(db, menu_id: int) -> list[dict]:
    cols = (
        Menu.menu_id, Menu.create_time, Menu.menu_name, Menu.order_num, Menu.status,
        Menu.perms, Menu.icon, Menu.component, Menu.menu_type, Menu.parent_menu_id,
    )
    # concat('.', mpath) not like '%.menuId.%'：排除自身及所有 mpath 含该 id 的子孙
    pattern = f"%.{menu_id}.%"
    stmt = select(*cols).where(func.concat(".", Menu.mpath).notlike(pattern))
    rows = (await db.execute(stmt)).all()
    return [_list_row_to_dict(r) for r in rows]


# 通过 id 查单条原始菜单（字段更全，含 isFrame/isCache/visible/path/query；对齐 NestJS findRawById）
async def find_raw_by_id(db, menu_id: int) -> dict | None:
    cols = (
        Menu.menu_id, Menu.create_time, Menu.menu_name, Menu.order_num, Menu.status,
        Menu.perms, Menu.icon, Menu.component, Menu.menu_type, Menu.is_frame,
        Menu.is_cache, Menu.visible, Menu.path, Menu.query, Menu.parent_menu_id,
    )
    row = (await db.execute(select(*cols).where(Menu.menu_id == menu_id))).first()
    if not row:
        return None
    return {
        "menuId": row.menu_id,
        "createTime": row.create_time,
        "menuName": row.menu_name,
        "orderNum": row.order_num,
        "status": row.status,
        "perms": row.perms,
        "icon": row.icon,
        "component": row.component,
        "menuType": row.menu_type,
        "isFrame": row.is_frame,
        "isCache": row.is_cache,
        "visible": row.visible,
        "path": row.path,
        "query": row.query,
        "parentId": row.parent_menu_id or 0,
    }


# 命名约定：通过 id 查实体（跨模块调用用）
async def get_by_id(db, menu_id: int) -> Menu | None:
    return (await db.execute(select(Menu).where(Menu.menu_id == menu_id))).scalar_one_or_none()


# 命名约定：通过 id 数组查实体列表（跨模块调用用）
async def list_by_ids(db, menu_ids: list[int]) -> list[Menu]:
    if not menu_ids:
        return []
    return list((await db.execute(select(Menu).where(Menu.menu_id.in_(menu_ids)))).scalars().all())


# 菜单树（下拉选择用，{id,label,children}；对齐 NestJS treeselect）
# TODO 租户管理员套餐菜单裁剪（currentTenantAllowedMenuIds），依赖 tenant 模块，P4 接入
async def treeselect(db) -> list[dict]:
    rows = (await db.execute(
        select(Menu.menu_id, Menu.menu_name, Menu.parent_menu_id).order_by(Menu.order_num.asc())
    )).all()
    nodes = [
        {"id": r.menu_id, "label": r.menu_name, "parentId": r.parent_menu_id or 0}
        for r in rows
    ]
    return handle_tree(nodes, id_key="id")


# 角色已选菜单 id 列表（menuCheckStrictly 时只保留叶子；对齐 NestJS getCheckedKeys）
async def get_checked_keys(db, role_id: int) -> list[int]:
    rows = (await db.execute(
        select(Menu.menu_id, Menu.mpath, Role.menu_check_strictly)
        .join(role_menus_menu, Menu.menu_id == role_menus_menu.c.menu_id)
        .join(Role, Role.role_id == role_menus_menu.c.role_id)
        .where(Role.role_id == role_id, Role.del_flag == "0")
    )).all()
    if not rows:
        return []
    menu_check_strictly = rows[0].menu_check_strictly
    items = [{"menuId": r.menu_id, "mpath": r.mpath or ""} for r in rows]
    if menu_check_strictly:
        # 父子联动严格：剔除"作为他人祖先"的节点，只留叶子（对齐 NestJS filter）
        kept = []
        for item in items:
            is_ancestor = any(
                other["menuId"] != item["menuId"]
                and ("." + other["mpath"]).find("." + str(item["menuId"]) + ".") >= 0
                for other in items
            )
            if not is_ancestor:
                kept.append(item)
        items = kept
    return [item["menuId"] for item in items]


# 通过 parentId 查直接子菜单（删除前校验用；对齐 NestJS findChildsByParentId）
async def find_childs_by_parent_id(db, parent_id: int) -> list[Menu]:
    return list((await db.execute(
        select(Menu).where(Menu.parent_menu_id == parent_id)
    )).scalars().all())


# 新增菜单（INSERT 后用自增 menuId 算 mpath = 父 mpath + menuId + "."；对齐 NestJS addOrUpdate）
async def create(db, dto: dict, oper: str) -> None:
    parent_mpath = ""
    parent_id = dto.get("parentId") or 0
    if parent_id:
        parent = await get_by_id(db, parent_id)
        if not parent:
            raise ApiException("父菜单不存在")
        parent_mpath = parent.mpath or ""
    now = utc_now()
    row = Menu(
        menu_name=dto["menuName"],
        parent_menu_id=parent_id or None,
        order_num=dto.get("orderNum", 0),
        path=dto.get("path") or "",
        component=dto.get("component"),
        query=dto.get("query"),
        is_frame=dto.get("isFrame", 1),
        is_cache=dto.get("isCache", "0"),
        menu_type=dto.get("menuType") or "",
        visible=dto.get("visible", "0"),
        status=dto.get("status", "0"),
        perms=dto.get("perms"),
        icon=dto.get("icon") or "#",
        mpath="",
        remark=dto.get("remark") or "",
        create_by=oper,
        update_by=oper,
        create_time=now,
        update_time=now,
    )
    db.add(row)
    await db.flush()
    row.mpath = f"{parent_mpath}{row.menu_id}."
    await db.commit()


# 修改菜单（重算 mpath，父变更时级联更新子树 mpath，对齐 TypeORM materialized-path save 行为）
async def update(db, dto: dict, oper: str) -> None:
    menu_id = dto["menuId"]
    row = await get_by_id(db, menu_id)
    if not row:
        raise ApiException("菜单不存在")
    old_mpath = row.mpath or ""
    parent_mpath = ""
    parent_id = dto.get("parentId") or 0
    if parent_id:
        parent = await get_by_id(db, parent_id)
        if not parent:
            raise ApiException("父菜单不存在")
        parent_mpath = parent.mpath or ""
        # 禁止挂到自身或子孙下（对齐 Go UpdateMenu 的自环校验）
        if ("." + parent_mpath).find("." + str(menu_id) + ".") >= 0:
            raise ApiException("不能将菜单挂载到自身或其子菜单下")
    row.menu_name = dto["menuName"]
    row.parent_menu_id = parent_id or None
    row.order_num = dto.get("orderNum", 0)
    row.path = dto.get("path") or ""
    row.component = dto.get("component")
    row.query = dto.get("query")
    row.is_frame = dto.get("isFrame", 1)
    row.is_cache = dto.get("isCache", "0")
    row.menu_type = dto.get("menuType") or ""
    row.visible = dto.get("visible", "0")
    row.status = dto.get("status", "0")
    row.perms = dto.get("perms")
    row.icon = dto.get("icon") or "#"
    if dto.get("remark") is not None:
        row.remark = dto["remark"]
    row.update_by = oper
    row.update_time = utc_now()
    new_mpath = f"{parent_mpath}{menu_id}."
    if old_mpath != new_mpath:
        row.mpath = new_mpath
        # 级联更新子树：把以 old_mpath 开头的后代 mpath 前缀替换为 new_mpath
        if old_mpath:
            await db.execute(
                Menu.__table__.update()
                .where(Menu.mpath.like(f"{old_mpath}%"), Menu.menu_id != menu_id)
                .values(mpath=func.replace(Menu.mpath, old_mpath, new_mpath))
            )
    await db.commit()


# 删除菜单（有子菜单禁删在 controller 校验；此处解绑 role_menus_menu 后删除；对齐 NestJS delete）
async def remove(db, menu_id: int) -> None:
    row = await get_by_id(db, menu_id)
    if not row:
        return
    # 先解绑角色关联（对齐 NestJS menu.roles=[] save），再删菜单本体
    await db.execute(delete(role_menus_menu).where(role_menus_menu.c.menu_id == menu_id))
    await db.execute(delete(Menu).where(Menu.menu_id == menu_id))
    await db.commit()
