# 角色管理入参：字段 camelCase 对齐前端（对齐 NestJS req-role.dto.ts）
from typing import Optional

from pydantic import BaseModel, Field


# 日期范围参数（对齐 ParamsDto，北京时间字符串）
class ParamsDto(BaseModel):
    beginTime: Optional[str] = None
    endTime: Optional[str] = None


# 分页查询（对齐 ReqRoleListDto extends PaginationDto）
class RoleListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    roleName: Optional[str] = None
    roleKey: Optional[str] = None
    status: Optional[str] = None
    params: Optional[ParamsDto] = None


# 新增/编辑角色（roleId 缺省为新增，对齐 ReqAddRoleDto/ReqUpdateRoleDto）
# menuIds 为菜单 id 数组，写入 role_menus_menu 关联表
class RoleSaveDto(BaseModel):
    roleId: Optional[int] = None
    roleName: str = Field(max_length=30)
    roleKey: str = Field(min_length=1, max_length=100)
    roleSort: int
    status: str
    dataScope: Optional[str] = None
    menuCheckStrictly: Optional[bool] = None
    deptCheckStrictly: Optional[bool] = None
    remark: Optional[str] = None
    menuIds: list[int] = []


# 分配数据权限（对齐 ReqDataScopeDto extends Role + deptIds）
class DataScopeDto(BaseModel):
    roleId: int
    dataScope: Optional[str] = None
    deptCheckStrictly: Optional[bool] = None
    deptIds: list[int] = []


# 改变角色状态（对齐 ReqChangeStatusDto）
class ChangeStatusDto(BaseModel):
    roleId: int
    status: str


# 单个取消用户角色授权（对齐 ReqCancelDto）
class CancelDto(BaseModel):
    roleId: int
    userId: int
