package com.qadmin.modules.system.social

import com.qadmin.common.PageQuery

// 社交登录模块入参 DTO（对齐 NestJS social.dto）。

// 客户端分页查询参数
class SocialClientListDto : PageQuery() {
    var name: String? = null
    var status: String? = null
}

// 社交登录入参（type 平台类型 + code 授权码 + redirectUri 回调地址）
class SocialLoginDto {
    var type: String? = null
    var code: String? = null
    var redirectUri: String? = null
}

// 绑定第三方账号入参（字段同登录）
class SocialBindDto {
    var type: String? = null
    var code: String? = null
    var redirectUri: String? = null
}
