import Crypto
import Foundation
import Vapor

// 短信发送器 —— 对齐 NestJS sys_sms_sender.ts。
// 内置渠道：debug（仅打印）/ http（通用 HTTP 网关）/ aliyun（Dysmsapi V3 ACS3-HMAC-SHA256）/ tencent（TC3-HMAC-SHA256）。
// 签名算法逐字对齐 NestJS，确保与各后端行为一致。
enum SmsSender {
    // 入口：按渠道编码分发
    static func send(_ req: Request, channel: SmsChannelRow, mobile: String, content: String,
                     apiTemplateId: String, params: [String: String]) async -> SendResult {
        switch channel.code {
        case "debug": return debugSend(mobile: mobile, content: content)
        case "http": return await httpSend(req, channel: channel, mobile: mobile, content: content, apiTemplateId: apiTemplateId, params: params)
        case "aliyun": return await aliyunSend(req, channel: channel, mobile: mobile, apiTemplateId: apiTemplateId, params: params)
        case "tencent": return await tencentSend(req, channel: channel, mobile: mobile, apiTemplateId: apiTemplateId, params: params)
        default:
            return SendResult(success: false, error: "短信渠道[\(channel.code)]暂未实现，请使用 debug/http/aliyun/tencent 或扩展 SmsSender")
        }
    }

    // ===== debug：仅打印 =====
    private static func debugSend(mobile: String, content: String) -> SendResult {
        Logger(label: "SmsSender").debug("[SMS-DEBUG] -> \(mobile): \(content)")
        return SendResult(success: true, error: nil)
    }

    // ===== http：通用 HTTP 网关 =====
    private static func httpSend(_ req: Request, channel: SmsChannelRow, mobile: String, content: String,
                                 apiTemplateId: String, params: [String: String]) async -> SendResult {
        if channel.apiUrl.isEmpty { return SendResult(success: false, error: "http 渠道未配置网关地址") }
        do {
            let payload = HttpSmsBody(mobile: mobile, content: content, signature: channel.signature,
                                      apiKey: channel.apiKey, apiTemplateId: apiTemplateId, params: params)
            let res = try await req.client.post(URI(string: channel.apiUrl)) { out in
                out.headers.contentType = .json
                try out.content.encode(payload)
            }
            if res.status.code >= 200 && res.status.code < 300 { return SendResult(success: true, error: nil) }
            return SendResult(success: false, error: "网关返回 \(res.status.code)")
        } catch {
            req.logger.report(error: error)
            return SendResult(success: false, error: String(describing: error))
        }
    }

    // ===== 阿里云 Dysmsapi V3（ACS3-HMAC-SHA256） =====
    private static func aliyunSend(_ req: Request, channel: SmsChannelRow, mobile: String,
                                   apiTemplateId: String, params: [String: String]) async -> SendResult {
        if channel.apiKey.isEmpty || channel.apiSecret.isEmpty { return SendResult(success: false, error: "aliyun 渠道未配置 apiKey/apiSecret") }
        if channel.signature.isEmpty { return SendResult(success: false, error: "aliyun 渠道未配置短信签名") }

        let host = "dysmsapi.aliyuncs.com"
        let version = "2017-05-25"
        let templateParam = jsonString(params)

        // 1. 业务参数（key 升序）；RPC 接口 query 拼 URL、body 空
        let query: [String: String] = [
            "PhoneNumbers": mobile,
            "SignName": channel.signature,
            "TemplateCode": apiTemplateId,
            "TemplateParam": templateParam,
        ]
        let canonicalQuery = query.keys.sorted()
            .map { "\(percentCode($0))=\(percentCode(query[$0]!))" }
            .joined(separator: "&")

        // 2. 空请求体哈希
        let hashedPayload = sha256Hex("")

        // 3. 规范化请求头
        let date = iso8601NoMillis(Date())
        var headers: [String: String] = [
            "host": host,
            "x-acs-version": version,
            "x-acs-action": "SendSms",
            "x-acs-date": date,
            "x-acs-signature-nonce": UUID().uuidString.lowercased(),
            "x-acs-content-sha256": hashedPayload,
        ]
        let signKeys = headers.keys.sorted()
        let canonicalHeaders = signKeys.map { "\($0):\(headers[$0]!.trimmingCharacters(in: .whitespaces))\n" }.joined()
        let signedHeaders = signKeys.joined(separator: ";")

        // 4. 计算 Authorization 签名
        let canonicalRequest = ["POST", "/", canonicalQuery, canonicalHeaders, signedHeaders, hashedPayload].joined(separator: "\n")
        let stringToSign = "ACS3-HMAC-SHA256\n" + sha256Hex(canonicalRequest)
        let signature = hmac256Hex(key: Data(channel.apiSecret.utf8), data: stringToSign)
        headers["Authorization"] = "ACS3-HMAC-SHA256 Credential=\(channel.apiKey), SignedHeaders=\(signedHeaders), Signature=\(signature)"

        // 5. 发起请求
        do {
            let res = try await req.client.post(URI(string: "https://\(host)/?\(canonicalQuery)")) { out in
                for (key, value) in headers { out.headers.replaceOrAdd(name: key, value: value) }
            }
            let json = decodeJson(res.body)
            if (json["Code"] as? String) == "OK" { return SendResult(success: true, error: nil) }
            let code = (json["Code"] as? String) ?? String(res.status.code)
            let message = (json["Message"] as? String) ?? "阿里云短信发送失败"
            return SendResult(success: false, error: "\(code): \(message)")
        } catch {
            req.logger.report(error: error)
            return SendResult(success: false, error: String(describing: error))
        }
    }

    // ===== 腾讯云 SMS（TC3-HMAC-SHA256） =====
    // 渠道字段：apiKey="secretId sdkAppId"，apiSecret=SecretKey，signature=SignName；apiTemplateId=TemplateId
    private static func tencentSend(_ req: Request, channel: SmsChannelRow, mobile: String,
                                    apiTemplateId: String, params: [String: String]) async -> SendResult {
        let parts = channel.apiKey.trimmingCharacters(in: .whitespaces).split(whereSeparator: { $0 == " " || $0 == "\t" }).map(String.init)
        guard parts.count >= 2, !parts[0].isEmpty, !parts[1].isEmpty else {
            return SendResult(success: false, error: "tencent 渠道 apiKey 需配置为 \"secretId sdkAppId\"")
        }
        let secretId = parts[0]
        let sdkAppId = parts[1]
        if channel.apiSecret.isEmpty { return SendResult(success: false, error: "tencent 渠道未配置 apiSecret") }

        let host = "sms.tencentcloudapi.com"
        let version = "2021-01-11"
        let region = "ap-guangzhou"
        let action = "SendSms"

        // 1. 请求体（TemplateParamSet 按参数值顺序）
        let templateParamSet = params.keys.sorted().map { params[$0]! }
        let body = TencentSmsBody(PhoneNumberSet: [mobile], SmsSdkAppId: sdkAppId, SignName: channel.signature,
                                  TemplateId: apiTemplateId, TemplateParamSet: templateParamSet)
        let bodyJson = (try? String(decoding: JSONEncoder().encode(body), as: UTF8.self)) ?? "{}"

        // 2. 规范化请求与签名
        let timestamp = Int(Date().timeIntervalSince1970)
        let date = utcDateOnly(timestamp)
        let canonicalHeaders = "content-type:application/json; charset=utf-8\nhost:\(host)\nx-tc-action:\(action.lowercased())\n"
        let signedHeaders = "content-type;host;x-tc-action"
        let canonicalRequest = ["POST", "/", "", canonicalHeaders, signedHeaders, sha256Hex(bodyJson)].joined(separator: "\n")
        let credentialScope = "\(date)/sms/tc3_request"
        let stringToSign = "TC3-HMAC-SHA256\n\(timestamp)\n\(credentialScope)\n\(sha256Hex(canonicalRequest))"

        let secretDate = hmac256(key: Data(("TC3" + channel.apiSecret).utf8), data: date)
        let secretService = hmac256(key: secretDate, data: "sms")
        let secretSigning = hmac256(key: secretService, data: "tc3_request")
        let signature = hmac256HexFromKey(key: secretSigning, data: stringToSign)

        let authorization = "TC3-HMAC-SHA256 Credential=\(secretId)/\(credentialScope), SignedHeaders=\(signedHeaders), Signature=\(signature)"
        let headers: [String: String] = [
            "Content-Type": "application/json; charset=utf-8",
            "Host": host,
            "X-TC-Action": action,
            "X-TC-Timestamp": String(timestamp),
            "X-TC-Version": version,
            "X-TC-Region": region,
            "Authorization": authorization,
        ]

        do {
            let res = try await req.client.post(URI(string: "https://\(host)")) { out in
                for (key, value) in headers { out.headers.replaceOrAdd(name: key, value: value) }
                out.body = ByteBuffer(string: bodyJson)
            }
            let json = decodeJson(res.body)
            let response = (json["Response"] as? [String: Any]) ?? [:]
            if let err = response["Error"] as? [String: Any] {
                return SendResult(success: false, error: "\(err["Code"] ?? ""): \(err["Message"] ?? "")")
            }
            if let statusSet = response["SendStatusSet"] as? [[String: Any]], let first = statusSet.first {
                if (first["Code"] as? String) == "Ok" { return SendResult(success: true, error: nil) }
                return SendResult(success: false, error: "\(first["Code"] ?? ""): \(first["Message"] ?? "")")
            }
            return SendResult(success: false, error: "腾讯云短信发送失败")
        } catch {
            req.logger.report(error: error)
            return SendResult(success: false, error: String(describing: error))
        }
    }

    // ===== 工具 =====

    private static func sha256Hex(_ data: String) -> String {
        SHA256.hash(data: Data(data.utf8)).map { String(format: "%02x", $0) }.joined()
    }

    private static func hmac256(key: Data, data: String) -> Data {
        let mac = HMAC<SHA256>.authenticationCode(for: Data(data.utf8), using: SymmetricKey(data: key))
        return Data(mac)
    }

    private static func hmac256Hex(key: Data, data: String) -> String {
        hmac256(key: key, data: data).map { String(format: "%02x", $0) }.joined()
    }

    private static func hmac256HexFromKey(key: Data, data: String) -> String {
        hmac256(key: key, data: data).map { String(format: "%02x", $0) }.joined()
    }

    // 阿里云 RPC percent 编码（空格→%20，*→%2A，~ 保留）
    private static func percentCode(_ str: String) -> String {
        var allowed = CharacterSet.alphanumerics
        allowed.insert(charactersIn: "-_.~")
        let encoded = str.addingPercentEncoding(withAllowedCharacters: allowed) ?? str
        return encoded
            .replacingOccurrences(of: "+", with: "%20")
            .replacingOccurrences(of: "*", with: "%2A")
            .replacingOccurrences(of: "%7E", with: "~")
    }

    // JSON 对象字符串（key 顺序稳定）
    private static func jsonString(_ params: [String: String]) -> String {
        guard let data = try? JSONSerialization.data(withJSONObject: params, options: [.sortedKeys]) else { return "{}" }
        return String(decoding: data, as: UTF8.self)
    }

    // ISO8601 去毫秒（aliyun x-acs-date：yyyy-MM-ddTHH:mm:ssZ）
    private static func iso8601NoMillis(_ date: Date) -> String {
        let fmt = DateFormatter()
        fmt.locale = Locale(identifier: "en_US_POSIX")
        fmt.dateFormat = "yyyy-MM-dd'T'HH:mm:ss'Z'"
        fmt.timeZone = TimeZone(identifier: "UTC")!
        return fmt.string(from: date)
    }

    // UTC 日期（tencent credentialScope：yyyy-MM-dd）
    private static func utcDateOnly(_ timestamp: Int) -> String {
        let fmt = DateFormatter()
        fmt.locale = Locale(identifier: "en_US_POSIX")
        fmt.dateFormat = "yyyy-MM-dd"
        fmt.timeZone = TimeZone(identifier: "UTC")!
        return fmt.string(from: Date(timeIntervalSince1970: TimeInterval(timestamp)))
    }

    // 解析响应 JSON（失败返回空字典）
    private static func decodeJson(_ body: ByteBuffer?) -> [String: Any] {
        guard var body, let bytes = body.readBytes(length: body.readableBytes),
              let json = try? JSONSerialization.jsonObject(with: Data(bytes)) as? [String: Any] else { return [:] }
        return json
    }
}

// http 渠道请求体
private struct HttpSmsBody: Content {
    var mobile: String
    var content: String
    var signature: String
    var apiKey: String
    var apiTemplateId: String
    var params: [String: String]
}

// 腾讯云请求体
private struct TencentSmsBody: Content {
    var PhoneNumberSet: [String]
    var SmsSdkAppId: String
    var SignName: String
    var TemplateId: String
    var TemplateParamSet: [String]
}
