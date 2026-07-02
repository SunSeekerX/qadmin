# 通知公告入参 DTO（对齐 NestJS req-notice.dto + Notice 实体），字段 camelCase 对齐前端
from typing import Optional

from pydantic import BaseModel, Field


# 分页查询入参（对齐 ReqNoeiceList，分页 noticeTitle/noticeType/createBy）
class NoticeListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    noticeTitle: Optional[str] = None
    noticeType: Optional[str] = None
    createBy: Optional[str] = None


# 新增入参（对齐 ReqAddNoticeDto = Notice 去掉 noticeId）
class NoticeCreateDto(BaseModel):
    noticeTitle: str = Field(max_length=50)
    noticeType: str
    noticeContent: Optional[str] = None
    status: Optional[str] = "0"


# 更新入参（对齐 update 直接收 Notice 实体，带 noticeId）
class NoticeUpdateDto(BaseModel):
    noticeId: int
    noticeTitle: str = Field(max_length=50)
    noticeType: str
    noticeContent: Optional[str] = None
    status: Optional[str] = "0"
