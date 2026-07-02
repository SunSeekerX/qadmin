# 邮件模块入参 DTO：字段 camelCase 对齐前端（对齐 NestJS mail.dto.ts）
from typing import Any, Optional

from pydantic import BaseModel


# ========== 账号 ==========


# 新增账号（对齐 ReqAddMailAccountDto = OmitType(MailAccount, ['id'])）
class MailAccountAddDto(BaseModel):
    name: Optional[str] = ""
    mail: str
    username: Optional[str] = ""
    password: Optional[str] = ""
    host: str
    port: int = 465
    ssl: Optional[str] = "1"
    status: Optional[str] = "0"


# 修改账号（对齐 ReqUpdateMailAccountDto extends ReqAddMailAccountDto + id）
class MailAccountUpdateDto(MailAccountAddDto):
    id: int


# 分页查询账号（对齐 ReqMailAccountListDto extends PaginationDto）
class MailAccountListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    mail: Optional[str] = None
    status: Optional[str] = None


# ========== 模板 ==========


# 新增模板（对齐 ReqAddMailTemplateDto = OmitType(MailTemplate, ['id'])）
class MailTemplateAddDto(BaseModel):
    code: str
    name: Optional[str] = ""
    nickname: Optional[str] = ""
    title: str
    content: str
    accountId: int = 0
    status: Optional[str] = "0"


# 修改模板（对齐 ReqUpdateMailTemplateDto extends ReqAddMailTemplateDto + id）
class MailTemplateUpdateDto(MailTemplateAddDto):
    id: int


# 分页查询模板（对齐 ReqMailTemplateListDto extends PaginationDto）
class MailTemplateListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    code: Optional[str] = None
    status: Optional[str] = None


# ========== 日志 / 发送 ==========


# 分页查询发送日志（对齐 ReqMailLogListDto extends PaginationDto）
class MailLogListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    toMail: Optional[str] = None
    sendStatus: Optional[str] = None


# 发送测试邮件（对齐 ReqSendMailDto）
class SendMailDto(BaseModel):
    to: str
    templateCode: str
    params: Optional[dict[str, Any]] = None
