package com.qadmin.modules.biz.isay

import com.qadmin.common.PageQuery

// 随言分页查询参数（对标 NestJS ReqIsayListDto：status/keyword 过滤 + 分页）
class IsayListDto : PageQuery() {
    var status: String? = null
    var keyword: String? = null
}

// 新增随言（对标 NestJS ReqAddIsayDto：content 必填，status 缺省 0；createBy/updateBy 由当前用户填充）
class CreateIsayDto {
    var content: String? = null
    var status: String? = null
}

// 修改随言（对标 NestJS ReqUpdateIsayDto：只改 content/status；updateBy 由当前用户填充）
class UpdateIsayDto {
    var id: Int? = null
    var content: String? = null
    var status: String? = null
}
