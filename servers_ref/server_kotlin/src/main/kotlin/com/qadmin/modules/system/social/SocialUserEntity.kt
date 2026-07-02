package com.qadmin.modules.system.social

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 社交用户（第三方账号，对齐 NestJS SocialUser / 芋道 system_social_user）。
// (client_type, openid) 唯一定位一个第三方账号。物理删除。rawInfo 存原始用户信息 JSON。
@TableName("social_user")
class SocialUserEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var clientType: String? = null
    var openid: String? = null
    var nickname: String? = ""
    var avatar: String? = ""
    var rawInfo: String? = null
}
