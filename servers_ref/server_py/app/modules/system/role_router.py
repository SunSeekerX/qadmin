# 角色管理路由（对齐 NestJS RoleController，路径绝对 /system/role）
# 静态/子资源路径 list/deptTree/dataScope/changeStatus/authUser/export 必须声明在 /{roleId} 之前，避免被路径参数吞掉
from typing import Optional

from fastapi import APIRouter, Depends, Form, Query
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.deps import get_current_user, repeat_submit, require_perm
from app.common.error_code import biz_error
from app.common.excel import build_xlsx, xlsx_response
from app.common.oper_log import oper_log
from app.core.redis_keys import AdminKeys
from app.core.response import ok, ok_data, ok_page
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.system import role_service
from app.modules.system.role_dto import CancelDto, ChangeStatusDto, DataScopeDto, RoleSaveDto

router = APIRouter()


# 取操作人 userName（登录时缓存在 admin:userName:token:{userId}，对齐 UserInfoPipe）
async def _oper_name(user: dict) -> str:
    return await redis.get(AdminKeys.name(user["userId"])) or ""


# 分页查询角色列表
@router.get("/system/role/list", dependencies=[Depends(require_perm("system:role:query"))])
async def list_role(
    db: AsyncSession = Depends(get_db),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    roleName: Optional[str] = None,
    roleKey: Optional[str] = None,
    status: Optional[str] = None,
    beginTime: Optional[str] = Query(None, alias="params[beginTime]"),
    endTime: Optional[str] = Query(None, alias="params[endTime]"),
):
    query = {
        "pageNum": pageNum, "pageSize": pageSize, "roleName": roleName,
        "roleKey": roleKey, "status": status,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    rows, total = await role_service.list_role(db, query)
    return ok_page(rows, total)


# 通过角色 id 查询该角色的数据权限部门树（返回 {checkedKeys, depts}）
@router.get("/system/role/deptTree/{roleId}", dependencies=[Depends(require_perm("system:role:query"))])
async def dept_tree(roleId: int, db: AsyncSession = Depends(get_db)):
    depts = await role_service.dept_treeselect(db)
    checked_keys = await role_service.get_dept_checked_keys(db, roleId)
    return ok({"checkedKeys": checked_keys, "depts": depts})


# 分配数据权限（改 data_scope + 自定义部门 role_depts_dept）
@router.put("/system/role/dataScope", dependencies=[Depends(oper_log("角色管理", "5")), Depends(repeat_submit())])
async def data_scope(body: DataScopeDto, user: dict = Depends(require_perm("system:role:edit")), db: AsyncSession = Depends(get_db)):
    await role_service.update_data_scope(db, body.model_dump(), await _oper_name(user))
    return ok()


# 更改角色状态
@router.put("/system/role/changeStatus", dependencies=[Depends(oper_log("角色管理", "3")), Depends(repeat_submit())])
async def change_status(body: ChangeStatusDto, user: dict = Depends(require_perm("system:role:edit")), db: AsyncSession = Depends(get_db)):
    await role_service.change_status(db, body.roleId, body.status, await _oper_name(user))
    return ok()


# 分页获取角色下已分配的用户列表
@router.get("/system/role/authUser/allocatedList", dependencies=[Depends(require_perm("system:role:query"))])
async def allocated_list(
    db: AsyncSession = Depends(get_db),
    roleId: int = Query(...),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    userName: Optional[str] = None,
    phonenumber: Optional[str] = None,
):
    query = {"pageNum": pageNum, "pageSize": pageSize, "userName": userName, "phonenumber": phonenumber}
    rows, total = await role_service.allocated_list(db, query, roleId, reverse=False)
    return ok_page(rows, total)


# 分页获取角色下未分配的用户列表
@router.get("/system/role/authUser/unallocatedList", dependencies=[Depends(require_perm("system:role:query"))])
async def unallocated_list(
    db: AsyncSession = Depends(get_db),
    roleId: int = Query(...),
    pageNum: Optional[int] = None,
    pageSize: Optional[int] = None,
    userName: Optional[str] = None,
    phonenumber: Optional[str] = None,
):
    query = {"pageNum": pageNum, "pageSize": pageSize, "userName": userName, "phonenumber": phonenumber}
    rows, total = await role_service.allocated_list(db, query, roleId, reverse=True)
    return ok_page(rows, total)


# 单个取消用户角色授权
@router.put("/system/role/authUser/cancel", dependencies=[Depends(oper_log("角色管理", "5")), Depends(repeat_submit())])
async def cancel(body: CancelDto, _user: dict = Depends(require_perm("system:role:edit")), db: AsyncSession = Depends(get_db)):
    await role_service.cancel(db, body.roleId, [body.userId])
    return ok()


# 批量取消用户角色授权（userIds 逗号分隔）
@router.put("/system/role/authUser/cancelAll", dependencies=[Depends(oper_log("角色管理", "5")), Depends(repeat_submit())])
async def cancel_all(
    db: AsyncSession = Depends(get_db),
    _user: dict = Depends(require_perm("system:role:edit")),
    roleId: int = Query(...),
    userIds: str = Query(...),
):
    user_id_arr = [int(x) for x in userIds.split(",") if x]
    await role_service.cancel(db, roleId, user_id_arr)
    return ok()


# 给角色批量分配用户（userIds 逗号分隔）
@router.put("/system/role/authUser/selectAll", dependencies=[Depends(oper_log("角色管理", "5")), Depends(repeat_submit())])
async def select_all(
    db: AsyncSession = Depends(get_db),
    _user: dict = Depends(require_perm("system:role:edit")),
    roleId: int = Query(...),
    userIds: str = Query(...),
):
    user_id_arr = [int(x) for x in userIds.split(",") if x]
    await role_service.select_all(db, roleId, user_id_arr)
    return ok()


# 导出角色列表为 xlsx（不分页取全量；状态 0=正常 1=停用）
# 对齐 NestJS：role/export 无权限守卫（仅登录即可）；列名对齐 Role @Excel
@router.post("/system/role/export", dependencies=[Depends(oper_log("角色管理", "6")), Depends(repeat_submit())])
async def export(
    db: AsyncSession = Depends(get_db),
    _user: dict = Depends(get_current_user),
    roleName: Optional[str] = Form(None),
    roleKey: Optional[str] = Form(None),
    status: Optional[str] = Form(None),
    beginTime: Optional[str] = Form(None, alias="params[beginTime]"),
    endTime: Optional[str] = Form(None, alias="params[endTime]"),
):
    query = {
        "roleName": roleName, "roleKey": roleKey, "status": status,
        "params": {"beginTime": beginTime, "endTime": endTime},
    }
    rows, _ = await role_service.list_role(db, query)
    excel_headers = ["角色ID", "角色名称", "角色权限字符串", "显示顺序", "角色状态"]
    data = [
        [r["roleId"], r["roleName"], r["roleKey"], r["roleSort"], "正常" if r["status"] == "0" else "停用"]
        for r in rows
    ]
    return xlsx_response(build_xlsx(excel_headers, data), "role.xlsx")


# 通过 id 查询角色
@router.get("/system/role/{roleId}", dependencies=[Depends(require_perm("system:role:query"))])
async def one(roleId: int, db: AsyncSession = Depends(get_db)):
    return ok_data(await role_service.get_by_id(db, roleId))


# 新增角色（+ 菜单关联 role_menus_menu）
@router.post("/system/role", dependencies=[Depends(oper_log("角色管理", "2")), Depends(repeat_submit())])
async def add(body: RoleSaveDto, user: dict = Depends(require_perm("system:role:add")), db: AsyncSession = Depends(get_db)):
    await role_service.create(db, body.model_dump(), await _oper_name(user))
    return ok()


# 编辑角色（+ 菜单关联重建）
@router.put("/system/role", dependencies=[Depends(oper_log("角色管理", "3")), Depends(repeat_submit())])
async def update(body: RoleSaveDto, user: dict = Depends(require_perm("system:role:edit")), db: AsyncSession = Depends(get_db)):
    # 编辑必须带有效 roleId(>0)，否则 create() 的 if role_id 分支会把它当新增→误创建（对齐 NestJS 更新 DTO @Min(1)）
    if not body.roleId or body.roleId < 1:
        raise biz_error("VALIDATION_FAILED")
    await role_service.create(db, body.model_dump(), await _oper_name(user))
    return ok()


# 删除角色（roleIds 逗号分隔，del_flag 逻辑删 + 清关联）
@router.delete("/system/role/{roleIds}", dependencies=[Depends(require_perm("system:role:remove")), Depends(oper_log("角色管理", "4"))])
async def delete(roleIds: str, user: dict = Depends(require_perm("system:role:remove")), db: AsyncSession = Depends(get_db)):
    ids = [int(x) for x in roleIds.split(",") if x]
    await role_service.remove(db, ids, await _oper_name(user))
    return ok()
