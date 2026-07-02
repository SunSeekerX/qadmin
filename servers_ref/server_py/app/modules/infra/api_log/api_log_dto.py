# API 日志入参：字段 camelCase 对齐前端（对齐 NestJS api_log.dto.ts）
from typing import Optional

from pydantic import BaseModel


# 日期范围参数（对齐 ParamsDto，北京时间字符串）
class ParamsDto(BaseModel):
    beginTime: Optional[str] = None
    endTime: Optional[str] = None


# 分页查询访问日志（对齐 ReqApiAccessLogListDto extends PaginationDto）
class ApiAccessLogListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    requestUrl: Optional[str] = None
    userId: Optional[int] = None
    params: Optional[ParamsDto] = None


# 分页查询错误日志（对齐 ReqApiErrorLogListDto extends PaginationDto）
class ApiErrorLogListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    requestUrl: Optional[str] = None
    processStatus: Optional[str] = None
