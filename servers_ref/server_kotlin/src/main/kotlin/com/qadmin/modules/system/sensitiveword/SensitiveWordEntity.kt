package com.qadmin.modules.system.sensitiveword

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity
import jakarta.validation.constraints.Size

// 敏感词实体（对标 NestJS SensitiveWord）。word 查重；物理删除。
// 审计列(create_time/update_time/create_by/update_by/remark/version)由 MetaObjectHandler 自动填充。
@TableName("sensitive_word")
class SensitiveWordEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    @field:Size(max = 64, message = "敏感词长度不能超过64个字符")
    var word: String? = null
    var status: String? = "0"
}
