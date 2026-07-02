package com.qadmin.modules.system.dict

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity
import jakarta.validation.constraints.Size

// 字典类型。dict_type 唯一。物理删除。
@TableName("sys_dict_type")
class DictTypeEntity : BaseEntity() {
    @TableId(value = "dict_id", type = IdType.AUTO)
    var dictId: Int? = null
    var dictName: String? = null
    @field:Size(max = 100, message = "字典类型长度不能超过100个字符")
    var dictType: String? = null
    var status: String? = "0"
}
