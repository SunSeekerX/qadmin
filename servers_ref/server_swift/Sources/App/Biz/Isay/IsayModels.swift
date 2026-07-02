import Vapor

// 随言模块 DTO + VO（对齐 NestJS modules_biz/isay）。表 biz_isay。
// public 列表公开（无鉴权，强制 status='0'）；其余端点按 biz:isay:add/query/edit/remove 权限串。

struct IsayVO: Content {
    var id: Int
    var content: String
    var status: String
    var createBy: String?
    var createTime: Date?
    var updateBy: String?
    var updateTime: Date?
    var remark: String?
}

// 公开列表条目（仅 id/content/createTime，对齐 NestJS publicList 的 select）
struct IsayPublicVO: Content {
    var id: Int
    var content: String
    var createTime: Date?
}

struct ReqIsayList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var status: String?
    var keyword: String?
}

struct ReqAddIsay: Content {
    var content: String
    var status: String?
}

struct ReqUpdateIsay: Content {
    var id: Int
    var content: String
    var status: String?
}
