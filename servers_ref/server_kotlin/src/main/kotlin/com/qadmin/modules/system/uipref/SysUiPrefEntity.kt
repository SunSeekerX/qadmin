package com.qadmin.modules.system.uipref

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 后台用户界面偏好（分页挡位记忆）。user_id 唯一。pagination 为 JSON 字符串 {位置key: pageSize}。
@TableName("sys_ui_pref")
class SysUiPrefEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var userId: Int? = null
    var pagination: String? = null
}
