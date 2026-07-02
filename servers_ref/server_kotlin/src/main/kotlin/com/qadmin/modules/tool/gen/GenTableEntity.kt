package com.qadmin.modules.tool.gen

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 代码生成业务表（等价 RuoYi gen_table）。bigint 主键用 Long。物理删除。审计列由 MetaObjectHandler 自动填充。
@TableName("gen_table")
class GenTableEntity : BaseEntity() {
    @TableId(value = "table_id", type = IdType.AUTO)
    var tableId: Long? = null
    var tableName: String? = null
    var tableComment: String? = null
    var className: String? = null
    var tplCategory: String? = "crud"
    var packageName: String? = null
    var moduleName: String? = null
    var businessName: String? = null
    var functionName: String? = null
    var functionAuthor: String? = null
    var genType: String? = "0"
    var genPath: String? = "/"
    var parentMenuId: Long? = null
    var treeCode: String? = null
    var treeParentCode: String? = null
    var treeName: String? = null
    var subTableName: String? = null
    var subTableFkName: String? = null

    // 非持久化：getInfo 时挂载字段列表，供前端编辑/生成（不映射 DB 列）
    @TableField(exist = false)
    var columns: List<GenTableColumnEntity>? = null
}
