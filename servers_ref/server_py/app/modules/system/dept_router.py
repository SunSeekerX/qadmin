# 部门路由（对齐 NestJS DeptController，路径绝对 /system/dept）
# 静态/多段路径 list、treeselect、list/exclude/{deptId}、roleDeptTreeselect/{roleId}
# 必须声明在 /{deptId} 之前，避免被路径参数吞掉
from fastapi import APIRouter, Depends
from sqlalchemy.ext.asyncio import AsyncSession

from app.common.data_scope import data_scope
from app.common.deps import repeat_submit, require_perm
from app.common.oper_log import oper_log
from app.core.redis_keys import AdminKeys
from app.core.response import ApiException, ok, ok_data
from app.db.session import get_db
from app.infra.redis import redis
from app.modules.system import dept_service
from app.modules.system.dept_dto import DeptCreateDto, DeptListDto, DeptUpdateDto

router = APIRouter()


# 取操作人用户名（对齐 UserInfoPipe 读 USER_USERNAME_KEY）
async def _oper_name(user_id: int) -> str:
    return await redis.get(AdminKeys.name(user_id)) or ""


# 部门列表（非分页，DataObj.create(deptArr) -> ok_data）
@router.get("/system/dept/list")
async def list_dept(query: DeptListDto = Depends(), db: AsyncSession = Depends(get_db),
                    user: dict = Depends(require_perm("system:dept:query"))):
    return ok_data(await dept_service.list_dept(db, query.model_dump(exclude_none=True)))


# 部门树结构（DataObj.create(deptTree) -> ok_data）；data_scope 按数据范围过滤(dept/user 别名)
@router.get("/system/dept/treeselect")
async def treeselect(db: AsyncSession = Depends(get_db),
                     user: dict = Depends(require_perm("system:dept:query")),
                     scope_sql: str = Depends(data_scope("dept", "user"))):
    return ok_data(await dept_service.treeselect(db, scope_sql))


# 查询除自己(含子树)外部门列表（DataObj.create(deptArr) -> ok_data）
@router.get("/system/dept/list/exclude/{dept_id}")
async def out_list(dept_id: int, db: AsyncSession = Depends(get_db),
                   user: dict = Depends(require_perm("system:dept:query"))):
    return ok_data(await dept_service.out_list(db, dept_id))


# 通过角色 id 查询数据权限（裸对象 {depts, checkedKeys} 平铺 -> ok）
@router.get("/system/dept/roleDeptTreeselect/{role_id}")
async def role_dept_treeselect(role_id: int, db: AsyncSession = Depends(get_db),
                               user: dict = Depends(require_perm("system:dept:query"))):
    depts = await dept_service.treeselect(db)
    checked_keys = await dept_service.get_checked_keys(db, role_id)
    return ok({"depts": depts, "checkedKeys": checked_keys})


# 通过 id 查询部门（findRawById -> DataObj.create -> ok_data）
@router.get("/system/dept/{dept_id}")
async def get_dept(dept_id: int, db: AsyncSession = Depends(get_db),
                   user: dict = Depends(require_perm("system:dept:query"))):
    return ok_data(await dept_service.find_raw_by_id(db, dept_id))


# 新增部门
@router.post("/system/dept", dependencies=[Depends(oper_log("部门管理", "2"))])
async def add_dept(dto: DeptCreateDto, db: AsyncSession = Depends(get_db),
                   user: dict = Depends(require_perm("system:dept:add")),
                   _: None = Depends(repeat_submit())):
    await dept_service.add_or_update(db, dto.model_dump(), await _oper_name(user["userId"]))
    return ok()


# 修改部门
@router.put("/system/dept", dependencies=[Depends(oper_log("部门管理", "3"))])
async def update_dept(dto: DeptUpdateDto, db: AsyncSession = Depends(get_db),
                      user: dict = Depends(require_perm("system:dept:edit")),
                      _: None = Depends(repeat_submit())):
    await dept_service.add_or_update(db, dto.model_dump(), await _oper_name(user["userId"]))
    return ok()


# 删除部门（有子部门禁删；del_flag 逻辑删）
@router.delete("/system/dept/{dept_id}", dependencies=[Depends(oper_log("部门管理", "4"))])
async def delete_dept(dept_id: int, db: AsyncSession = Depends(get_db),
                      user: dict = Depends(require_perm("system:dept:remove"))):
    childs = await dept_service.find_childs_by_parent_id(db, dept_id)
    if childs:
        raise ApiException("该部门下还存在其他部门，无法删除")
    await dept_service.remove(db, dept_id, await _oper_name(user["userId"]))
    return ok()
