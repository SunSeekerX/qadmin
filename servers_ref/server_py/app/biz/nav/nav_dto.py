# nav 入参 DTO：字段 camelCase 对齐前端（对齐 NestJS dto/category.dto.ts + website.dto.ts）
# 约束逐字对齐 NestJS class-validator：分类名 @Length(2,50)；网站名 @Length(2,100)、url @IsUrl、
# 描述 @Length(2,200)、颜色 @Length(7,7)+@Matches(^#[0-9A-Fa-f]{6}$)
from typing import Optional

from pydantic import BaseModel, Field

# @IsUrl 语义：要求带 http/https 协议的合法 URL（example.com 无协议应拒绝）
_URL_PATTERN = r"^https?://[^\s/$.?#].[^\s]*$"


# 创建分类（对齐 CreateCategoryDto：name 必填 @Length(2,50)）
class CreateCategoryDto(BaseModel):
    name: str = Field(min_length=2, max_length=50)
    sort: Optional[int] = None


# 更新分类（对齐 UpdateCategoryDto：name 可选 @Length(2,50)）
class UpdateCategoryDto(BaseModel):
    name: Optional[str] = Field(default=None, min_length=2, max_length=50)
    sort: Optional[int] = None


# 创建网站（对齐 CreateWebsiteDto）
class CreateWebsiteDto(BaseModel):
    name: str = Field(min_length=2, max_length=100)
    description: Optional[str] = Field(default=None, min_length=2, max_length=200)
    url: str = Field(pattern=_URL_PATTERN)
    color: Optional[str] = Field(default=None, min_length=7, max_length=7, pattern=r"^#[0-9A-Fa-f]{6}$")
    sort: Optional[int] = None
    categoryId: int


# 更新网站（对齐 UpdateWebsiteDto，全部可选）
class UpdateWebsiteDto(BaseModel):
    name: Optional[str] = Field(default=None, min_length=2, max_length=100)
    description: Optional[str] = Field(default=None, max_length=200)
    url: Optional[str] = Field(default=None, pattern=_URL_PATTERN)
    color: Optional[str] = Field(default=None, min_length=7, max_length=7, pattern=r"^#[0-9A-Fa-f]{6}$")
    sort: Optional[int] = None
    categoryId: Optional[int] = None
    remark: Optional[str] = None


# 更新排序入参（对齐 @Body('sort') sort）
class UpdateSortDto(BaseModel):
    sort: int
