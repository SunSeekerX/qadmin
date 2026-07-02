package com.qadmin.modules.system.post

import com.qadmin.common.PageQuery

// 岗位分页查询参数（对齐 NestJS ReqPostListDto / Go List 查询参数）
class PostListDto : PageQuery() {
    var postCode: String? = null
    var postName: String? = null
    var status: String? = null
}
