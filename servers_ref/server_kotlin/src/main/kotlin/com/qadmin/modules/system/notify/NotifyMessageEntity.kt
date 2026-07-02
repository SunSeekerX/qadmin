package com.qadmin.modules.system.notify

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity
import java.time.LocalDateTime

// 站内信消息（对齐 NestJS NotifyMessage）。按 user_id 归属，程序关联；物理删除。审计列自动填充。
// 列全为 snake_case，camelCase 属性靠 map-underscore-to-camel-case 自动映射，无需 @TableField。
// notify_message 表无 version 列（见 init.sql），覆盖基类乐观锁字段为非持久化，避免 INSERT 引用不存在的列。
@TableName("notify_message")
class NotifyMessageEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var userId: Int? = 0
    var templateId: Int? = 0
    var templateCode: String? = ""
    var templateNickname: String? = ""
    var templateContent: String? = null
    var templateType: String? = "system"
    var readStatus: String? = "0"
    var readTime: LocalDateTime? = null
}
