import Foundation

// 日志脱敏：按字段名 denylist 递归打码请求参数，防密码/第三方密钥写入 API 访问/错误日志。
// 逐字对齐 NestJS log_scrub.ts scrubSensitiveData：命中字段名整值替换为掩码。
enum LogScrub {
    private static let mask = "***"
    // 命中即认为敏感：密码/密钥/令牌/盐/凭据等（对齐 NestJS SENSITIVE_FIELD_PATTERN）
    private static let pattern = "pass|pwd|secret|token|apikey|accesskey|secretkey|privatekey|salt|credential|authorization"

    private static func isSensitive(_ key: String) -> Bool {
        key.range(of: pattern, options: [.regularExpression, .caseInsensitive]) != nil
    }

    // 递归打码：命中 denylist 的字段整值替换为掩码；返回新值
    static func scrub(_ value: Any) -> Any {
        if let dict = value as? [String: Any] {
            var result: [String: Any] = [:]
            for (k, v) in dict {
                result[k] = isSensitive(k) ? mask : scrub(v)
            }
            return result
        }
        if let arr = value as? [Any] {
            return arr.map { scrub($0) }
        }
        return value
    }
}
