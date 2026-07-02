# 站内信入参：字段 camelCase 对齐前端（对齐 NestJS notify.dto.ts）
from typing import Optional

from pydantic import BaseModel


# 新增/编辑模板（id 缺省为新增，对齐 ReqAddNotifyTemplateDto = OmitType(NotifyTemplate,['id']) 与 PUT 体加 id）
# content 在 NestJS @IsString() 必填；nickname/type/status 有默认值视为可选
class NotifyTemplateSaveDto(BaseModel):
    id: Optional[int] = None
    name: str
    code: str
    content: str
    nickname: str = ""
    type: str = "system"
    status: str = "0"
    remark: Optional[str] = None


# 分页查询模板（对齐 ReqNotifyTemplateListDto extends PaginationDto）
class NotifyTemplateListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    name: Optional[str] = None
    code: Optional[str] = None
    status: Optional[str] = None


# 我的消息分页（对齐 ReqMyMessageListDto）
class MyMessageListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    readStatus: Optional[str] = None


# 标记已读（对齐 ReqReadDto）
class ReadDto(BaseModel):
    ids: list[int]


# 按模板发送站内信（测试/手动，对齐 ReqSendNotifyDto）
class SendNotifyDto(BaseModel):
    templateCode: str
    userId: int
    params: Optional[dict] = None
