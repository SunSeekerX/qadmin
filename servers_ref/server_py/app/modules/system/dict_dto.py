# 字典模块入参 DTO：字段 camelCase 对齐前端，对齐 NestJS dto/req-dict.dto.ts
from typing import Optional

from pydantic import BaseModel, Field


# 分页查询参数（beginTime/endTime 为北京时间字符串，service 内转 UTC）
class ParamsDto(BaseModel):
    beginTime: Optional[str] = None
    endTime: Optional[str] = None


# 分页查询字典类型
class ReqDictTypeListDto(BaseModel):
    pageNum: int = 1
    pageSize: int = 10
    dictName: Optional[str] = None
    dictType: Optional[str] = None
    status: Optional[str] = None
    params: Optional[ParamsDto] = None


# 新增字典类型（对齐 ReqAddDictTypeDto = DictType 去 dictId）
class ReqAddDictTypeDto(BaseModel):
    dictName: str
    dictType: str = Field(max_length=100)
    status: str = "0"
    remark: Optional[str] = None


# 编辑字典类型（带 dictId）
class ReqUpdateDictTypeDto(BaseModel):
    dictId: int
    dictName: str
    dictType: str = Field(max_length=100)
    status: str = "0"
    remark: Optional[str] = None


# 分页查询字典数据
class ReqDictDataListDto(BaseModel):
    pageNum: int = 1
    pageSize: int = 10
    dictType: str
    dictLabel: Optional[str] = None
    status: Optional[str] = None


# 新增字典数据（对齐 ReqAddDictDataDto = ReqUpdateDictDataDto 去 dictCode）
class ReqAddDictDataDto(BaseModel):
    dictType: str
    dictSort: int = 0
    dictLabel: str
    dictValue: str
    cssClass: Optional[str] = None
    listClass: Optional[str] = None
    isDefault: Optional[str] = "N"
    status: str = "0"
    remark: Optional[str] = None


# 编辑字典数据（带 dictCode）
class ReqUpdateDictDataDto(BaseModel):
    dictCode: int
    dictType: str
    dictSort: int = 0
    dictLabel: str
    dictValue: str
    cssClass: Optional[str] = None
    listClass: Optional[str] = None
    isDefault: Optional[str] = "N"
    status: str = "0"
    remark: Optional[str] = None
