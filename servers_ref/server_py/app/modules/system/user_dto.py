# 用户管理入参：字段 camelCase 对齐前端（对齐 NestJS req-user.dto.ts）
from typing import Optional

from pydantic import BaseModel, Field


# 日期范围参数（对齐 ParamsDto，北京时间字符串）
class ParamsDto(BaseModel):
    beginTime: Optional[str] = None
    endTime: Optional[str] = None


# 新增/编辑用户（对齐 ReqAddUserDto / ReqUpdateUserDto；编辑带 userId，新增无）
# password 仅新增用；编辑时 password 由 OmitType 去掉，这里设为可选保持兼容
class UserSaveDto(BaseModel):
    userId: Optional[int] = None
    userName: str
    nickName: str
    password: Optional[str] = None
    userType: Optional[str] = "00"
    email: Optional[str] = None
    phonenumber: Optional[str] = None
    sex: Optional[str] = "0"
    avatar: Optional[str] = ""
    status: Optional[str] = "0"
    remark: Optional[str] = None
    deptId: Optional[int] = None
    postIds: list[int] = []
    roleIds: list[int] = []


# 更改密码（对齐 ReqResetPwdDto）
class ResetPwdDto(BaseModel):
    userId: int
    password: str


# 改本人密码（对齐 ReqSysUpdateSelfPwd：oldPassword/newPassword 从 body 取）
class UpdateSelfPwdDto(BaseModel):
    oldPassword: str
    newPassword: str


# 更改用户状态（对齐 ReqChangeStatusDto）
class ChangeStatusDto(BaseModel):
    userId: int
    status: str


# 更改自己的用户信息（对齐 ReqUpdataSelfDto）
class UpdateSelfDto(BaseModel):
    nickName: Optional[str] = None
    phonenumber: Optional[str] = None
    email: Optional[str] = None
    sex: Optional[str] = None
    avatar: Optional[str] = None


# 保存个人分页偏好（对齐 ReqUpdatePaginationPrefDto：key @IsNotEmpty @MaxLength(100)、size @Min(1) @Max(1000)）
class UpdatePaginationPrefDto(BaseModel):
    key: str = Field(min_length=1, max_length=100)
    size: int = Field(ge=1, le=1000)
