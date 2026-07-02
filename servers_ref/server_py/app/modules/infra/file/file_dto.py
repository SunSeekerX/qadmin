# 文件模块入参：字段 camelCase 对齐前端（对齐 NestJS file.dto.ts）
from typing import Literal, Optional

from pydantic import BaseModel


# 新增存储配置（对齐 ReqAddFileConfigDto = OmitType(FileConfig,['id'])）
class FileConfigAddDto(BaseModel):
    name: str
    storage: Literal["local", "s3", "ftp", "sftp"] = "local"
    config: dict
    master: Optional[str] = "0"


# 编辑存储配置（对齐 ReqUpdateFileConfigDto，多 id）
class FileConfigUpdateDto(FileConfigAddDto):
    id: int
