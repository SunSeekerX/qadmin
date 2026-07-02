# 菜单入参：字段 camelCase 对齐前端（对齐 NestJS req-menu.dto.ts）
from typing import Optional

from pydantic import BaseModel


# 菜单列表查询（对齐 ReqMenuListDto，非分页，menuName 模糊 + status 精确）
class MenuListDto(BaseModel):
    menuName: Optional[str] = None
    status: Optional[str] = None


# 新增/修改菜单（对齐 ReqAddMenuDto / ReqUpdateMenu，menuId 缺省为新增）
# parentId 为父菜单 id（0 表示顶级），mpath 由后端算不由前端传
class MenuSaveDto(BaseModel):
    menuId: Optional[int] = None
    menuName: str
    parentId: int = 0
    orderNum: int = 0
    path: str = ""
    component: Optional[str] = None
    query: Optional[str] = None
    isFrame: int = 1
    isCache: str = "0"
    menuType: str = ""
    visible: str = "0"
    status: str = "0"
    perms: Optional[str] = None
    icon: str = "#"
    remark: Optional[str] = None
