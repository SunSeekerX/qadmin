package com.qadmin.modules.tool.gen

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 代码生成字段表（等价 RuoYi gen_table_column）。bigint 主键用 Long。字段名与前端 editTable.vue 绑定保持一致。
@TableName("gen_table_column")
class GenTableColumnEntity : BaseEntity() {
    @TableId(value = "column_id", type = IdType.AUTO)
    var columnId: Long? = null
    var tableId: Long? = 0
    var columnName: String? = null
    var columnComment: String? = null
    var columnType: String? = null
    // 保留 RuoYi 字段名 javaType（前端下拉值：Long/String/Integer/Double/BigDecimal/Date/Boolean）
    var javaType: String? = "String"
    var javaField: String? = null
    var isPk: String? = "0"
    var isIncrement: String? = "0"
    var isRequired: String? = "0"
    var isInsert: String? = "0"
    var isEdit: String? = "0"
    var isList: String? = "0"
    var isQuery: String? = "0"
    var queryType: String? = "EQ"
    var htmlType: String? = "input"
    var dictType: String? = null
    var sort: Int? = 0
}
