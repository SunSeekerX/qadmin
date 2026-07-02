package com.qadmin.modules.system.social

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 社交登录客户端配置（对齐 NestJS SocialClient / 芋道 system_social_client）。
// 通用 OAuth2：字段名(openidField/nicknameField/avatarField)可配以适配各平台。type 逻辑唯一。物理删除。
// 列均为 snake_case，map-underscore-to-camel-case 自动映射，无需 @TableField。
@TableName("social_client")
class SocialClientEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var name: String? = ""
    var type: String? = null
    var clientId: String? = ""
    // 私有项目，凭据允许明文存储（评审已豁免），不加密
    var clientSecret: String? = ""
    var authorizeUrl: String? = ""
    var tokenUrl: String? = ""
    var userInfoUrl: String? = ""
    var scope: String? = ""
    var openidField: String? = "id"
    var nicknameField: String? = "name"
    var avatarField: String? = "avatar_url"
    var status: String? = "0"
}
