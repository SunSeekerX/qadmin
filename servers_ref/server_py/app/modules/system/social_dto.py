# 社交登录入参：字段 camelCase 对齐前端（对齐 NestJS social.dto.ts）
from typing import Optional

from pydantic import BaseModel


# 新增客户端（对齐 ReqAddSocialClientDto = OmitType(SocialClient, ['id'])，含 client 全字段不含 id）
class SocialClientAddDto(BaseModel):
    name: Optional[str] = ""
    type: str
    clientId: Optional[str] = ""
    clientSecret: Optional[str] = ""
    authorizeUrl: Optional[str] = ""
    tokenUrl: Optional[str] = ""
    userInfoUrl: Optional[str] = ""
    scope: Optional[str] = ""
    openidField: Optional[str] = "id"
    nicknameField: Optional[str] = "name"
    avatarField: Optional[str] = "avatar_url"
    status: Optional[str] = "0"
    remark: Optional[str] = None


# 编辑客户端（对齐 ReqUpdateSocialClientDto extends ReqAddSocialClientDto + id）
class SocialClientUpdateDto(SocialClientAddDto):
    id: int


# 社交登录（对齐 ReqSocialLoginDto）
class SocialLoginDto(BaseModel):
    type: str
    code: str
    redirectUri: str


# 绑定第三方账号（对齐 ReqSocialBindDto extends ReqSocialLoginDto）
class SocialBindDto(SocialLoginDto):
    pass
