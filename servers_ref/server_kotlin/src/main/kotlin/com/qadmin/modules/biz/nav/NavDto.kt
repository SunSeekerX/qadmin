package com.qadmin.modules.biz.nav

import com.qadmin.common.PageQuery

// 导航分类分页查询参数（对齐前端 listNavCategory：pageNum/pageSize）
class NavCategoryListDto : PageQuery()

// 导航网站分页查询参数（对齐前端 listNavCategoryWebsites：pageNum/pageSize；categoryId 走路径参数）
class NavWebsiteListDto : PageQuery()

// 创建分类（对标 NestJS CreateCategoryDto）
class CreateNavCategoryDto {
    var name: String? = null
    var sort: Int? = null
    var remark: String? = null
}

// 修改分类（对标 NestJS UpdateCategoryDto：只 name/sort/remark，不接受 id/审计列）
class UpdateNavCategoryDto {
    var name: String? = null
    var sort: Int? = null
    var remark: String? = null
}

// 创建网站（对标 NestJS CreateWebsiteDto）
class CreateNavWebsiteDto {
    var name: String? = null
    var description: String? = null
    var url: String? = null
    var color: String? = null
    var sort: Int? = null
    var categoryId: Int? = null
    var remark: String? = null
}

// 修改网站（对标 NestJS UpdateWebsiteDto：全部可选，只覆盖提交字段，不接受 id/审计列）
class UpdateNavWebsiteDto {
    var name: String? = null
    var description: String? = null
    var url: String? = null
    var color: String? = null
    var sort: Int? = null
    var categoryId: Int? = null
    var remark: String? = null
}
