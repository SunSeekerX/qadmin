# isay 入参 DTO（对齐 NestJS isay.dto.ts）
# 新增需 content（status 可选默认 0）；更新需 id，只改 content/status
from typing import Optional

from pydantic import BaseModel


# 新增随言（对齐 ReqAddIsayDto = OmitType(BizIsay, ['id'])，实际只用 content/status）
class CreateIsayDto(BaseModel):
    content: str
    status: Optional[str] = None


# 更新随言（对齐 ReqUpdateIsayDto，service 只取 content/status）
class UpdateIsayDto(BaseModel):
    id: int
    content: Optional[str] = None
    status: Optional[str] = None
