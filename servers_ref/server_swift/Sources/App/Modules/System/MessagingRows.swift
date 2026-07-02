import Foundation
import Vapor

// 批次3 通知类模块 DB 行/VO（mail/sms/notify/social/sensitive_word）。
// 既作 SQLKit 解码目标，又作响应体；查询用 AS camelCase 对齐字段。
// 敏感列（password/apiKey/apiSecret/clientSecret）出参打码，见各 Service。
// 这些表均无 tenant_id 列，不做租户隔离（对齐 NestJS：非 TenantBaseEntity）。

// ========== 邮件 ==========

struct SysMailAccountVO: Content {
    var id: Int
    var name: String
    var mail: String
    var username: String
    var password: String
    var host: String
    var port: Int
    var ssl: String
    var status: String
    var createBy: String?
    var createTime: Date?
    var updateBy: String?
    var updateTime: Date?
    var remark: String?
}

// 启用账号下拉（模板选择）
struct SysMailAccountSimpleVO: Content {
    var id: Int
    var name: String
    var mail: String
}

struct SysMailTemplateVO: Content {
    var id: Int
    var code: String
    var name: String
    var nickname: String
    var title: String
    var content: String
    var accountId: Int
    var status: String
    var createBy: String?
    var createTime: Date?
    var updateBy: String?
    var updateTime: Date?
    var remark: String?
}

struct SysMailLogVO: Content {
    var id: Int
    var accountId: Int
    var templateId: Int
    var templateCode: String
    var toMail: String
    var title: String
    var content: String?
    var sendStatus: String
    var errorMsg: String
    var createTime: Date?
}

// ========== 短信 ==========

struct SysSmsChannelVO: Content {
    var id: Int
    var signature: String
    var code: String
    var apiUrl: String
    var apiKey: String
    var apiSecret: String
    var status: String
    var createBy: String?
    var createTime: Date?
    var updateBy: String?
    var updateTime: Date?
    var remark: String?
}

// 启用渠道下拉（模板选择）
struct SysSmsChannelSimpleVO: Content {
    var id: Int
    var signature: String
    var code: String
}

struct SysSmsTemplateVO: Content {
    var id: Int
    var code: String
    var name: String
    var content: String
    var apiTemplateId: String
    var channelId: Int
    var status: String
    var createBy: String?
    var createTime: Date?
    var updateBy: String?
    var updateTime: Date?
    var remark: String?
}

struct SysSmsLogVO: Content {
    var id: Int
    var channelId: Int
    var templateId: Int
    var templateCode: String
    var mobile: String
    var content: String?
    var params: String?
    var sendStatus: String
    var errorMsg: String
    var createTime: Date?
}

// 渠道发送所需字段（不打码，仅服务内部用）
struct SmsChannelRow: Codable {
    var id: Int
    var signature: String
    var code: String
    var apiUrl: String
    var apiKey: String
    var apiSecret: String
}

// ========== 站内信 ==========

struct SysNotifyTemplateVO: Content {
    var id: Int
    var name: String
    var code: String
    var nickname: String
    var content: String
    var type: String
    var status: String
    var createBy: String?
    var createTime: Date?
    var updateBy: String?
    var updateTime: Date?
    var remark: String?
}

struct SysNotifyMessageVO: Content {
    var id: Int
    var userId: Int
    var templateId: Int
    var templateCode: String
    var templateNickname: String
    var templateContent: String
    var templateType: String
    var readStatus: String
    var readTime: Date?
    var createTime: Date?
}

// ========== 社交 ==========

struct SysSocialClientVO: Content {
    var id: Int
    var name: String
    var type: String
    var clientId: String
    var clientSecret: String
    var authorizeUrl: String
    var tokenUrl: String
    var userInfoUrl: String
    var scope: String
    var openidField: String
    var nicknameField: String
    var avatarField: String
    var status: String
    var createBy: String?
    var createTime: Date?
    var updateBy: String?
    var updateTime: Date?
    var remark: String?
}

// 社交客户端发送/换取所需字段（含明文 clientSecret，仅服务内部用）
struct SocialClientRow: Codable {
    var id: Int
    var type: String
    var clientId: String
    var clientSecret: String
    var authorizeUrl: String
    var tokenUrl: String
    var userInfoUrl: String
    var scope: String
    var openidField: String
    var nicknameField: String
    var avatarField: String
}

// 社交用户行
struct SocialUserRow: Codable {
    var id: Int
    var clientType: String
    var openid: String
    var nickname: String
    var avatar: String
}

// 我的绑定列表行
struct SysSocialUserBindVO: Content {
    var id: Int
    var userId: Int
    var clientType: String
    var socialUserId: Int
    var createTime: Date?
}

// 社交登录响应 { code, msg, data:{ bound } }（未绑定时）
struct SocialUnboundResponse: Content {
    var code = 200
    var msg = "Ok"
    var data: SocialUnboundData
    init() { self.data = SocialUnboundData(bound: false) }
}

struct SocialUnboundData: Content {
    var bound: Bool
}

// ========== 敏感词 ==========

struct SysSensitiveWordVO: Content {
    var id: Int
    var word: String
    var status: String
    var createBy: String?
    var createTime: Date?
    var updateBy: String?
    var updateTime: Date?
    var remark: String?
}

// 敏感词检测结果 { valid, words, replaced }
struct SensitiveTestResult: Content {
    var valid: Bool
    var words: [String]
    var replaced: String
}

// 发送结果 { success, error? }（邮件/短信发送返回）
struct SendResult: Content {
    var success: Bool
    var error: String?
}
