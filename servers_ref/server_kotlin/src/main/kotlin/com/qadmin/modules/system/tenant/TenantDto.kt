package com.qadmin.modules.system.tenant

import com.qadmin.common.PageQuery

// 租户分页查询参数（对齐 NestJS ReqTenantListDto）
class TenantListDto : PageQuery() {
    var name: String? = null
    var status: String? = null
}

// 租户自助注册（公开，无需登录）
class TenantRegisterDto {
    var uuid: String? = null
    var code: String? = null
    var name: String? = null
    var contactName: String? = null
    var contactMobile: String? = null
    var username: String? = null
    var password: String? = null
}

// 租户套餐分页查询参数（对齐 NestJS ReqPackageListDto）
class TenantPackageListDto : PageQuery() {
    var name: String? = null
    var status: String? = null
}
