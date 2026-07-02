import Vapor

// 跨模块共用的分页 + 业务时区日期范围基础类型（原在 RbacDtos，因 monitor/messaging/infra/gen/proxy 各模块列表 DTO 均依赖，抽到 Core 保持依赖方向单向）。

// 业务时区日期范围（前端 params[beginTime]/params[endTime]）。
// 注：Vapor query 用 `params[beginTime]` 形式解码进嵌套结构；缺省整体 nil。
struct ParamsDto: Content {
    var beginTime: String?
    var endTime: String?
}

// 分页基础字段（pageNum 1 基；pageSize 条数）
protocol Paginated {
    var pageNum: Int? { get }
    var pageSize: Int? { get }
}

extension Paginated {
    // mysql OFFSET（pageNum 1 基；缺省不偏移）
    var offset: Int { (pageNum.map { max($0 - 1, 0) } ?? 0) * (pageSize ?? 0) }
    // mysql LIMIT（缺省 0 = 不限，由 service 兜底）
    var limit: Int { pageSize ?? 0 }
}
