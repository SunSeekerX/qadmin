import Foundation
import Vapor

// monitor 模块 DB 行/VO（sys_job/mon_job_log/mon_oper_log/mon_logininfor）。
// 既作 SQLKit 解码目标，又作响应体；查询用 AS camelCase 对齐字段。
// 时间列 DB 存 UTC，Date 经 ISO8601 编码出参（对齐前端 luxon 解析）。

// ========== 定时任务 ==========

struct MonJobVO: Content {
    var jobId: Int
    var jobName: String
    var jobGroup: String
    var invokeTarget: String?
    var cronExpression: String
    var misfirePolicy: String
    var concurrent: String
    var status: String
    var tenantScope: String
    var createBy: String?
    var createTime: Date?
    var updateBy: String?
    var updateTime: Date?
    var remark: String?
}

// 调度循环内部用的精简行（list status='0' tick 用）
struct MonJobSchedRow: Content {
    var jobId: Int
    var jobName: String
    var jobGroup: String
    var invokeTarget: String?
    var cronExpression: String
    var misfirePolicy: String
    var concurrent: String
    var status: String
    var tenantScope: String
}

struct MonJobLogVO: Content {
    var jobLogId: Int
    var jobName: String
    var jobGroup: String
    var invokeTarget: String
    var jobMessage: String?
    var status: String
    var exceptionInfo: String
    var createTime: Date?
}

// ========== 操作日志 ==========

struct MonOperLogVO: Content {
    var operId: Int
    var title: String
    var businessType: String
    var method: String
    var requestMethod: String
    var operatorType: String
    var operName: String
    var deptName: String
    var operUrl: String
    var operIp: String
    var operLocation: String
    var operParam: String
    var jsonResult: String
    var status: Int
    var errorMsg: String
    var operTime: Date?
}

// ========== 登录日志 ==========

struct MonLogininforVO: Content {
    var infoId: Int
    var userName: String
    var ipaddr: String
    var loginLocation: String
    var browser: String
    var os: String
    var status: String
    var msg: String
    var loginTime: Date?
    var riskScore: Int
    var riskDetail: String
}

// ========== 在线用户（Redis JSON，非 DB 行） ==========

// 在线会话快照（写入见 LoginService writeSession + 登录切片，对齐 NestJS AdminOnlineFields）。
// 强退需 jwtToken 撤销登录态，故解码包含该字段。
struct AdminOnlineFields: Content {
    var userName: String?
    var ipaddr: String?
    var loginLocation: String?
    var browser: String?
    var os: String?
    var status: String?
    var msg: String?
    var loginTime: String?
    var tokenId: String?
    var deptName: String?
    var sessionId: String?
    var jwtToken: String?
}

// 在线用户列表出参（对齐 NestJS ResMonOnlineDto）
struct MonOnlineVO: Content {
    var tokenId: String
    var userName: String
    var browser: String
    var deptName: String
    var ipaddr: String
    var loginTime: String
    var os: String
    // 会话剩余秒数，-1=无过期时间
    var expireSec: Int
    // 会话过期时刻（UTC 裸串，expireSec<0 时为空串）
    var expireTime: String
}

// ========== Worker 列表 / 指标聚合出参 ==========

struct WorkerInfoVO: Content {
    var id: String
    var lang: String
    var pid: Int
    var hostname: String
    var startedAt: String
}
