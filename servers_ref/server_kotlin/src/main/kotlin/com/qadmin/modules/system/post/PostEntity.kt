package com.qadmin.modules.system.post

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity
import jakarta.validation.constraints.Size

// 岗位实体。post_code 唯一。物理删除。
@TableName("sys_post")
class PostEntity : BaseEntity() {
    @TableId(value = "post_id", type = IdType.AUTO)
    var postId: Int? = null
    @field:Size(max = 64, message = "岗位编码长度不能超过64个字符")
    var postCode: String? = null
    @field:Size(max = 50, message = "岗位名称长度不能超过50个字符")
    var postName: String? = null
    var postSort: Int? = 0
    var status: String? = "0"
    var tenantId: Int? = 0
}
