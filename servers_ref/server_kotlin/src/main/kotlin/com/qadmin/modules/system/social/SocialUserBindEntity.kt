package com.qadmin.modules.system.social

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 社交账号与后台用户绑定关系（对齐 NestJS SocialUserBind / 芋道 system_social_user_bind，程序关联无外键）。
// 物理删除。按 (user_id) 查我的绑定；按 (client_type, social_user_id) 反查绑定的后台用户。
@TableName("social_user_bind")
class SocialUserBindEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var userId: Int? = 0
    var clientType: String? = null
    var socialUserId: Int? = 0
}
