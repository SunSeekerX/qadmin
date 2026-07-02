package com.qadmin.modules.system.dict

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 字典数据。主键列名就叫 dict_data（与表名同名）。dict_type_dict_id 关联 sys_dict_type.dict_id。
@TableName("sys_dict_data")
class DictDataEntity : BaseEntity() {
    @TableId(value = "dict_data", type = IdType.AUTO)
    var dictCode: Int? = null
    var dictSort: Int? = 0
    var dictLabel: String? = null
    var dictValue: String? = null
    var cssClass: String? = null
    var listClass: String? = null
    var isDefault: String? = "N"
    var status: String? = "0"

    @TableField("dict_type_dict_id")
    var dictTypeId: Int? = null
}
