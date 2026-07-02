import Vapor

// infra 模块 DTO + VO（对齐 NestJS infra.entities.ts/infra.dto.ts、PHP 输出键）。
// 日志表 api_access_log/api_error_log 无 BaseEntity；file/file_config 含审计列。

// ========== api_log 查询 DTO ==========

struct ReqApiAccessLogList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var requestUrl: String?
    var userId: Int?
    var params: ParamsDto?
}

struct ReqApiErrorLogList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var requestUrl: String?
    var processStatus: String?
}

// ========== api_log VO ==========

struct ApiAccessLogVO: Content {
    var id: Int
    var userId: Int
    var requestMethod: String
    var requestUrl: String
    var requestParams: String?
    var userIp: String
    var userAgent: String
    var status: Int
    var resultCode: Int
    var resultMsg: String
    var duration: Int
    var createTime: Date?
}

struct ApiErrorLogVO: Content {
    var id: Int
    var userId: Int
    var requestMethod: String
    var requestUrl: String
    var requestParams: String?
    var userIp: String
    var userAgent: String
    var exceptionName: String
    var exceptionMessage: String?
    var exceptionStackTrace: String?
    var processStatus: String
    var createTime: Date?
}

// ========== file 查询 DTO ==========

struct ReqInfraFileList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var name: String?
}

struct ReqInfraFileConfigList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var name: String?
}

// 存储配置新增/编辑 body（config 为任意 JSON 对象，解码为 StorageConfig）
struct ReqInfraFileConfig: Content {
    var id: Int?
    var name: String
    var storage: String
    var config: StorageConfig
    var master: String?
}

// ========== file VO ==========

struct InfraFileVO: Content {
    var id: Int
    var configId: Int
    var name: String
    var path: String
    var url: String
    var type: String
    var size: Int
    var createBy: String
    var createTime: Date?
    var updateBy: String
    var updateTime: Date?
    var remark: String
}

// 上传响应 data:{ id, name, url, size }
struct UploadResultVO: Content {
    var id: Int
    var name: String
    var url: String
    var size: Int
}

// 存储配置 VO（config 出参打码）
struct InfraFileConfigVO: Content {
    var id: Int
    var name: String
    var storage: String
    var config: StorageConfig
    var master: String
    var createBy: String
    var createTime: Date?
    var updateBy: String
    var updateTime: Date?
    var remark: String
}
