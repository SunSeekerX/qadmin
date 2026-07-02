package com.qadmin.modules.system.config

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity
import jakarta.validation.constraints.Pattern
import jakarta.validation.constraints.Size

// 系统参数。表名 sys_config。config_key 逻辑唯一。物理删除。
@TableName("sys_config")
class ConfigEntity : BaseEntity() {
    @TableId(value = "config_id", type = IdType.AUTO)
    var configId: Int? = null
    var configName: String? = ""
    @field:Size(max = 100, message = "参数键名长度不能超过100个字符")
    var configKey: String? = ""
    @field:Size(max = 500, message = "参数键值长度不能超过500个字符")
    var configValue: String? = ""
    @field:Pattern(regexp = "[YN]", message = "系统内置只能为 Y 或 N")
    var configType: String? = "N"
}
