# 短信入参：字段 camelCase 对齐前端（对齐 NestJS sms.dto.ts）
from typing import Any, Optional

from pydantic import BaseModel


# ========== 渠道 ==========


# 新增/修改渠道（id 缺省为新增；对齐 ReqAddSmsChannelDto = OmitType(SmsChannel,['id']) 与 PUT 体）
class SmsChannelSaveDto(BaseModel):
    id: Optional[int] = None
    signature: Optional[str] = ""
    code: str
    apiUrl: Optional[str] = ""
    apiKey: Optional[str] = ""
    apiSecret: Optional[str] = ""
    status: Optional[str] = "0"
    remark: Optional[str] = None


# ========== 模板 ==========


# 新增/修改模板（id 缺省为新增；对齐 ReqAddSmsTemplateDto = OmitType(SmsTemplate,['id']) 与 PUT 体）
class SmsTemplateSaveDto(BaseModel):
    id: Optional[int] = None
    code: str
    name: Optional[str] = ""
    content: str
    apiTemplateId: Optional[str] = ""
    channelId: int = 0
    status: Optional[str] = "0"
    remark: Optional[str] = None


# ========== 发送 ==========


# 发送测试短信（对齐 ReqSendSmsDto）
class SendSmsDto(BaseModel):
    mobile: str
    templateCode: str
    params: Optional[dict[str, Any]] = None
