# 岗位 DTO：入参字段 camelCase 对齐前端（对齐 NestJS req-post.dto.ts + 实体字段）
from typing import Optional

from pydantic import BaseModel, Field, field_validator


# postName 禁含 <script>（对齐 NestJS 实体 @Matches(/^(?!.*<script)/i)）
# pydantic v2 的 pattern 用 Rust regex 不支持 lookahead，故用 field_validator 实现
def _reject_script(v: str) -> str:
    if v is not None and "<script" in v.lower():
        raise ValueError("不能包含 <script>")
    return v


# 分页查询入参（对齐 ReqPostListDto extends PaginationDto）
class PostListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    postCode: Optional[str] = None
    postName: Optional[str] = None
    status: Optional[str] = None


# 新增岗位入参（对齐 ReqAddPostDto = Post 去掉 postId）
class PostCreateDto(BaseModel):
    postCode: str = Field(max_length=64)
    postName: str = Field(max_length=50)
    postSort: int
    status: str
    remark: Optional[str] = None

    _v_name = field_validator("postName")(_reject_script)


# 修改岗位入参（对齐 update：整 Post 实体含 postId）
class PostUpdateDto(BaseModel):
    postId: int
    postCode: str = Field(max_length=64)
    postName: str = Field(max_length=50)
    postSort: int
    status: str
    remark: Optional[str] = None

    _v_name = field_validator("postName")(_reject_script)
