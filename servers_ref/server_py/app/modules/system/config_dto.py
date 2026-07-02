# 参数设置入参：字段 camelCase 对齐前端（对齐 NestJS req-sys-config.dto.ts）
from typing import Optional

from pydantic import BaseModel, Field


# 日期范围参数（对齐 ParamsDto，北京时间字符串）
class ParamsDto(BaseModel):
    beginTime: Optional[str] = None
    endTime: Optional[str] = None


# 分页查询（对齐 ReqConfigListDto extends PaginationDto）
class ConfigListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    configName: Optional[str] = None
    configKey: Optional[str] = None
    configType: Optional[str] = None
    params: Optional[ParamsDto] = None


# 新增/修改（configId 缺省为新增，对齐 ReqAddConfigDto = OmitType(SysConfig,['configId']) 与 PUT 体）
class ConfigSaveDto(BaseModel):
    configId: Optional[int] = None
    configName: str
    configKey: str = Field(max_length=100)
    configValue: str = Field(max_length=500)
    configType: str = Field(default="N", pattern=r"^[YN]$")
    remark: Optional[str] = None
