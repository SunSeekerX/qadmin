import Vapor

// 批次3 通知类模块请求 DTO（mail/sms/notify/social/sensitive_word）。
// 对齐 NestJS system.dto.ts 对应 DTO；字段名对齐前端提交。
// 列表查询走 req.query.decode；新增/编辑走 req.content.decode（JSON body）。

// ========== 邮件：账号 ==========

struct ReqSysMailAccountList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var mail: String?
    var status: String?
}

struct ReqAddSysMailAccount: Content {
    var id: Int?            // 编辑时带
    var name: String?
    var mail: String
    var username: String?
    var password: String?
    var host: String
    var port: Int
    var ssl: String?
    var status: String?
}

// ========== 邮件：模板 ==========

struct ReqSysMailTemplateList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var code: String?
    var status: String?
}

struct ReqAddSysMailTemplate: Content {
    var id: Int?            // 编辑时带
    var code: String
    var name: String?
    var nickname: String?
    var title: String
    var content: String
    var accountId: Int
    var status: String?
}

// ========== 邮件：日志 / 发送 ==========

struct ReqSysMailLogList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var toMail: String?
    var sendStatus: String?
}

struct ReqSendSysMail: Content {
    var to: String
    var templateCode: String
    var params: [String: String]?
}

// ========== 短信：渠道 ==========

struct ReqSysSmsChannelList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var signature: String?
    var status: String?
}

struct ReqAddSysSmsChannel: Content {
    var id: Int?            // 编辑时带
    var signature: String?
    var code: String
    var apiUrl: String?
    var apiKey: String?
    var apiSecret: String?
    var status: String?
}

// ========== 短信：模板 ==========

struct ReqSysSmsTemplateList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var code: String?
    var status: String?
}

struct ReqAddSysSmsTemplate: Content {
    var id: Int?            // 编辑时带
    var code: String
    var name: String?
    var content: String
    var apiTemplateId: String?
    var channelId: Int
    var status: String?
}

// ========== 短信：日志 / 发送 ==========

struct ReqSysSmsLogList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var mobile: String?
    var sendStatus: String?
}

struct ReqSendSysSms: Content {
    var mobile: String
    var templateCode: String
    var params: [String: String]?
}

// ========== 站内信：模板 ==========

struct ReqSysNotifyTemplateList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var name: String?
    var code: String?
    var status: String?
}

struct ReqAddSysNotifyTemplate: Content {
    var id: Int?            // 编辑时带
    var name: String
    var code: String
    var nickname: String?
    var content: String
    var type: String?
    var status: String?
}

// ========== 站内信：我的消息 ==========

struct ReqSysMyMessageList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var readStatus: String?
}

struct ReqSysRead: Content {
    var ids: [Int]
}

struct ReqSendSysNotify: Content {
    var templateCode: String
    var userId: Int
    var params: [String: String]?
}

// ========== 社交：客户端 ==========

struct ReqSysSocialClientList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var name: String?
    var status: String?
}

struct ReqAddSysSocialClient: Content {
    var id: Int?            // 编辑时带
    var name: String?
    var type: String
    var clientId: String
    var clientSecret: String
    var authorizeUrl: String
    var tokenUrl: String
    var userInfoUrl: String
    var scope: String?
    var openidField: String?
    var nicknameField: String?
    var avatarField: String?
    var status: String?
}

// ========== 社交：登录 / 绑定 ==========

struct ReqSysSocialLogin: Content {
    var type: String
    var code: String
    var redirectUri: String
}

// ========== 敏感词 ==========

struct ReqSysSensitiveWordList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var word: String?
    var status: String?
}

struct ReqAddSysSensitiveWord: Content {
    var id: Int?            // 编辑时带
    var word: String
    var status: String?
}

struct ReqSysSensitiveTest: Content {
    var text: String
}
