# 敏感词入参：字段 camelCase 对齐前端（对齐 NestJS sensitive_word.dto.ts）
from typing import Optional

from pydantic import BaseModel, Field


# 分页查询（对齐 ReqSensitiveWordListDto extends PaginationDto，word 模糊 status 精确）
class SensitiveWordListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    word: Optional[str] = None
    status: Optional[str] = None


# 新增（对齐 ReqAddSensitiveWordDto = OmitType(SensitiveWord,['id'])，status 默认正常）
class SensitiveWordAddDto(BaseModel):
    word: str = Field(max_length=64)
    status: str = "0"


# 编辑（对齐 ReqUpdateSensitiveWordDto extends Add + id）
class SensitiveWordUpdateDto(BaseModel):
    id: int
    word: str = Field(max_length=64)
    status: str = "0"


# 检测文本（对齐 ReqSensitiveTestDto）
class SensitiveTestDto(BaseModel):
    text: str
