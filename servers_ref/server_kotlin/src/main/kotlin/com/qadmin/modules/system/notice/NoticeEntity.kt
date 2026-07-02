package com.qadmin.modules.system.notice

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity
import jakarta.validation.constraints.Size

// 通知公告。notice_type 1通知 2公告。物理删除。
@TableName("sys_notice")
class NoticeEntity : BaseEntity() {
    @TableId(value = "notice_id", type = IdType.AUTO)
    var noticeId: Int? = null
    @field:Size(max = 50, message = "公告标题长度不能超过50个字符")
    var noticeTitle: String? = null
    var noticeType: String? = null
    var noticeContent: String? = null
    var status: String? = "0"
    var tenantId: Int? = 0
}
