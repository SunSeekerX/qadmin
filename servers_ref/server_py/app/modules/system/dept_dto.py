# 部门入参：字段 camelCase 对齐前端（对齐 NestJS req-dept.dto.ts）
from typing import Optional

from pydantic import BaseModel


# 列表查询（对齐 ReqDeptListDto，deptName 模糊 / status 精确，非分页）
class DeptListDto(BaseModel):
    deptName: Optional[str] = None
    status: Optional[str] = None


# 新增部门（对齐 ReqAddDeptDto = OmitType(Dept,['deptId']) + parentId）
class DeptCreateDto(BaseModel):
    parentId: int
    deptName: str
    orderNum: int = 0
    leader: Optional[str] = None
    phone: Optional[str] = None
    email: Optional[str] = None
    status: str = "0"


# 修改部门（对齐 ReqUpdateDept = Dept + parentId，含 deptId）
class DeptUpdateDto(BaseModel):
    deptId: int
    parentId: int
    deptName: str
    orderNum: int = 0
    leader: Optional[str] = None
    phone: Optional[str] = None
    email: Optional[str] = None
    status: str = "0"
