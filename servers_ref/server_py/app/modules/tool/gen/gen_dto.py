# 代码生成入参：字段 camelCase 对齐前端（对齐 NestJS gen.dto.ts）
from typing import Optional

from pydantic import BaseModel


# 已导入生成表列表查询（对齐 ReqGenTableListDto extends PaginationDto）
class GenTableListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    tableName: Optional[str] = None
    tableComment: Optional[str] = None


# DB 待导入表列表查询（对齐 ReqDbTableListDto extends PaginationDto）
class DbTableListDto(BaseModel):
    pageNum: Optional[int] = None
    pageSize: Optional[int] = None
    tableName: Optional[str] = None
    tableComment: Optional[str] = None


# 单列配置（对齐 GenTableColumn，前端 editTable 提交的字段子集）
class GenTableColumnDto(BaseModel):
    columnId: Optional[int] = None
    columnComment: Optional[str] = None
    javaType: Optional[str] = None
    javaField: Optional[str] = None
    isInsert: Optional[str] = None
    isEdit: Optional[str] = None
    isList: Optional[str] = None
    isQuery: Optional[str] = None
    isRequired: Optional[str] = None
    queryType: Optional[str] = None
    htmlType: Optional[str] = None
    dictType: Optional[str] = None
    sort: Optional[int] = None


# 修改生成配置（表字段 + 各列配置，对齐 UpdateGenTableDto extends GenTable）
class UpdateGenTableDto(BaseModel):
    tableId: int
    tableComment: Optional[str] = None
    className: Optional[str] = None
    functionName: Optional[str] = None
    functionAuthor: Optional[str] = None
    remark: Optional[str] = None
    genType: Optional[str] = None
    genPath: Optional[str] = None
    moduleName: Optional[str] = None
    businessName: Optional[str] = None
    packageName: Optional[str] = None
    parentMenuId: Optional[int] = None
    tplCategory: Optional[str] = None
    treeCode: Optional[str] = None
    treeName: Optional[str] = None
    treeParentCode: Optional[str] = None
    subTableName: Optional[str] = None
    subTableFkName: Optional[str] = None
    columns: Optional[list[GenTableColumnDto]] = None
