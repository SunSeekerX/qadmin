import Vapor

// monitor 模块请求 DTO（对齐 NestJS monitor.dto.ts）。
// 列表查询走 req.query.decode；新增/编辑走 req.content.decode（JSON body）。

// ========== 定时任务 ==========

struct ReqMonJobList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var jobName: String?
    var jobGroup: String?
    var status: String?
}

// 新增/编辑任务（编辑带 jobId）
struct ReqAddMonJob: Content {
    var jobId: Int?
    var jobName: String
    var jobGroup: String?
    var invokeTarget: String
    var cronExpression: String
    var misfirePolicy: String?
    var concurrent: String?
    var status: String?
    var tenantScope: String?
    var remark: String?
}

struct ReqMonJobChangeStatus: Content {
    var jobId: Int
    var status: String
}

struct ReqMonJobRun: Content {
    var jobGroup: String?
    var jobId: Int
}

struct ReqMonJobLogList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var jobName: String?
    var jobGroup: String?
    var status: String?
    var params: ParamsDto?
}

// ========== 操作日志 ==========

struct ReqMonOperLogList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var title: String?
    var operName: String?
    var businessType: String?
    var status: Int?
    var orderByColumn: String?
    var isAsc: String?
    var params: ParamsDto?
}

// ========== 登录日志 ==========

struct ReqMonLogininforList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var ipaddr: String?
    var userName: String?
    var status: String?
    var orderByColumn: String?
    var isAsc: String?
    var params: ParamsDto?
}

// ========== 在线用户 ==========

struct ReqMonOnline: Content {
    var ipaddr: String?
    var userName: String?
}

// ========== 数据库 / ClickHouse 浏览 ==========

// 表数据分页查询（pageNum/pageSize 经 Paginated 折算 offset/limit）
struct ReqMonTableData: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var filterColumn: String?
    var filterValue: String?
    var filterMode: String?      // 默认 like，"exact" 精确
    var orderByColumn: String?
    var isAsc: String?           // ascending / descending
}

struct ReqChTableData: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var filterColumn: String?
    var filterValue: String?
    var filterMode: String?
    var orderByColumn: String?
    var isAsc: String?
}

// ========== 资源趋势 ==========

struct ReqTableSizeTrend: Content {
    var tableName: String
    var days: Int?
}

struct ReqRedisMemoryHistory: Content {
    var limit: Int?
}
