import Vapor

// 导航模块 DTO + VO（对齐 NestJS modules_biz/nav）。
// 表 biz_nav_category（分类）/ biz_nav_website（网站，列名 categoryId 为 camelCase）。
// data 端点公开；分类/网站读端点仅需登录；写端点按 biz:nav:add/edit/remove 权限串。

// ========== 分类 ==========

struct NavCategoryVO: Content {
    var id: Int
    var name: String
    var sort: Int
}

struct ReqCreateNavCategory: Content {
    var name: String
    var sort: Int?
    var remark: String?
}

struct ReqUpdateNavCategory: Content {
    var name: String?
    var sort: Int?
    var remark: String?
}

// ========== 网站 ==========

struct NavWebsiteVO: Content {
    var id: Int
    var name: String
    var description: String
    var url: String
    var color: String?
    var sort: Int
    var categoryId: Int
}

struct ReqCreateNavWebsite: Content {
    var name: String
    var description: String?
    var url: String
    var color: String?
    var sort: Int?
    var categoryId: Int
    var remark: String?
}

struct ReqUpdateNavWebsite: Content {
    var name: String?
    var description: String?
    var url: String?
    var color: String?
    var sort: Int?
    var categoryId: Int?
    var remark: String?
}

// ========== 排序 / 通用 ==========

struct ReqNavSort: Content {
    var sort: Int
}

// 完整导航数据结构（data 端点）
struct NavDataItem: Content {
    var id: Int
    var name: String
    var sort: Int
    var items: [NavDataWebsite]
}

struct NavDataWebsite: Content {
    var id: Int
    var name: String
    var description: String
    var url: String
    var color: String?
    var sort: Int
}

// 通用 { success: bool } 载荷（deleteCategory/updateSort/checkUrl 用）
struct SuccessFlag: Content {
    var success: Bool
}
