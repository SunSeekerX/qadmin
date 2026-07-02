# 租户/套餐入参：字段 camelCase 对齐前端（对齐 NestJS tenant.dto.ts）
from typing import Optional

from pydantic import BaseModel

# ========== 租户 ==========


# 新增租户（对齐 ReqAddTenantDto = OmitType(Tenant,['tenantId','contactUserId']) + 管理员账号/密码）
class AddTenantDto(BaseModel):
    name: str
    contactName: Optional[str] = ""
    contactMobile: Optional[str] = ""
    website: Optional[str] = None
    status: Optional[str] = "0"
    packageId: int
    expireTime: Optional[str] = None
    accountCount: Optional[int] = 0
    remark: Optional[str] = None
    username: str
    password: str


# 编辑租户（对齐 ReqUpdateTenantDto extends ReqAddTenantDto + tenantId）
class UpdateTenantDto(AddTenantDto):
    tenantId: int


# 租户自助注册（公开，无需登录，对齐 ReqRegisterTenantDto）
class RegisterTenantDto(BaseModel):
    uuid: str
    code: str
    name: str
    contactName: Optional[str] = None
    contactMobile: Optional[str] = None
    username: str
    password: str


# 分页查询租户（对齐 ReqTenantListDto extends PaginationDto）
class TenantListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    name: Optional[str] = None
    status: Optional[str] = None


# ========== 租户套餐 ==========


# 新增套餐（对齐 ReqAddPackageDto = OmitType(TenantPackage,['packageId'])）
class AddPackageDto(BaseModel):
    name: str
    status: Optional[str] = "0"
    menuIds: list[int] = []
    remark: Optional[str] = None


# 编辑套餐（对齐 ReqUpdatePackageDto extends ReqAddPackageDto + packageId）
class UpdatePackageDto(AddPackageDto):
    packageId: int


# 分页查询套餐（对齐 ReqPackageListDto extends PaginationDto）
class PackageListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    name: Optional[str] = None
    status: Optional[str] = None
