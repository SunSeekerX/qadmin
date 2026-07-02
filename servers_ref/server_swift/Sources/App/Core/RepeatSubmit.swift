import Foundation
import Vapor

// 防重复提交中间件（逐字对齐 NestJS guards.ts RepeatSubmitGuard + @RepeatSubmit）。
// 语义：同 用户+方法+url(含query)+请求数据 在 interval 秒内重复提交则拦截（抛"请求过于频繁"）。
// key = `repeat_submit:{userId}:{method}:{url}`（NestJS 真值源裸前缀，非 qadmin:）。各后端 API 前缀不同，key 天然按后端隔离。
    // 指纹 = JSON({ body, query })（对齐 NestJS JSON.stringify({ body, prams, query })；prams=路径参数已含在 url 里，省略不影响判别力）：
    //   NestJS 真值源是 JSON.parse → JSON.stringify：保留 key 首次出现位置、重复 key 取末值；非法 JSON 直接 400；
    //   字符串按 JS UTF-16 语义处理（lone surrogate 合法并以 \uXXXX 重新输出）；数字按 JS Number→String 归一化。
    //   body 分流：JSON 走递归下降 parser + JS stringify 等价输出；multipart 取文本字段(剔文件，按 part 出现顺序)；其它(form/text)取原文。
// 须放在 RequiresPermissions 之后（对齐 NestJS guard 链 RolePermission→RepeatSubmit，权限通过才写防重 key）、JWTGuard 之后（取 userId）。
struct RepeatSubmit: AsyncMiddleware {
    let interval: Int
    let message: String

    init(interval: Int = 5, message: String = "请求过于频繁") {
        self.interval = interval
        self.message = message
    }

    func respond(to req: Request, chainingTo next: AsyncResponder) async throws -> Response {
        // 指纹为 nil = body 非法 JSON：对齐 NestJS（body-parser 先于 guard 跑，malformed JSON 直接 400，
        // RepeatSubmitGuard 根本不执行），故此处直接 400 且不碰 Redis。Vapor 的 req.content.decode(JSON)
        // 实际只抛 JSONDecoder/DecodingError，交给 handler 会落 500，不符合 NestJS。
        guard let data = fingerprint(req) else {
            throw Abort(.badRequest, reason: "Invalid JSON")
        }
        let uid = req.authedUser.map { String($0.userId) } ?? "anon"
        let key = RedisKeys.repeatSubmit(uid, req.method.rawValue, req.url.string)
        let allow = try await RedisService.repeatSubmitAllow(req.application.redis, key: key, body: data, interval: interval)
        if !allow { throw apiError(message) }
        return try await next.respond(to: req)
    }

    // 指纹 = {"body":<bodyJson>,"query":<queryJson>}，全程保留顺序、确定性。
    // 返回 nil = body 是非法 JSON（application/json 解析失败）→ 上层跳过防重，对齐 NestJS。
    private func fingerprint(_ req: Request) -> String? {
        guard let body = normalizedBody(req) else { return nil }
        return "{\"body\":\(body),\"query\":\(normalizedQuery(req))}"
    }

    // body 按 Content-Type 规范化为 JSON 字符串片段（顺序保留）。
    // 返回 nil 仅当 application/json 解析失败（malformed）；其余类型恒有值。
    private func normalizedBody(_ req: Request) -> String? {
        guard let buffer = req.body.data, buffer.readableBytes > 0 else { return "{}" }
        let contentType = req.headers.first(name: .contentType) ?? ""
        // multipart：取文本字段、剔除文件字节（对齐 Multer：带 filename 的 part 归 req.file，文本 part 归 request.body）
        if contentType.contains("multipart/form-data") {
            return multipartTextFieldsJson(req)
        }
        let raw = buffer.getString(at: buffer.readerIndex, length: buffer.readableBytes) ?? ""
        // JSON：解析后按 JS JSON.stringify 规则重序列化（保留 key 顺序，归一化 \uXXXX 转义与数字字面量、重复 key 取末值），
        // 精确等价 NestJS JSON.stringify(request.body)；解析失败返回 nil（malformed → 跳过防重，对齐 NestJS body-parser 先 400）
        if contentType.contains("application/json") {
            return RepeatSubmit.canonicalizeJson(raw)
        }
        // form-urlencoded / text 等：原文作 JSON 字符串值
        return RepeatSubmit.jsonQuote(raw)
    }

    // query 规范化为 JSON 对象片段：按首次出现顺序保留 key；重复 key 折成数组（与 Express/NestJS query parser 一致）；
    // '+' 先还原为空格，再 percent-decode（对齐 x-www-form-urlencoded / querystring 语义）。
    private func normalizedQuery(_ req: Request) -> String {
        guard let qs = req.url.query, !qs.isEmpty else { return "{}" }
        var order: [String] = []
        var values: [String: [String]] = [:]
        for pair in qs.split(separator: "&") {
            let kv = pair.split(separator: "=", maxSplits: 1)
            let key = RepeatSubmit.decodeQueryComponent(kv.first.map(String.init) ?? "")
            if key.isEmpty { continue }
            let value = kv.count > 1 ? RepeatSubmit.decodeQueryComponent(String(kv[1])) : ""
            if values[key] == nil { order.append(key) }
            values[key, default: []].append(value)
        }
        let parts = order.map { key in
            let list = values[key] ?? []
            if list.count <= 1 {
                return "\(RepeatSubmit.jsonQuote(key)):\(RepeatSubmit.jsonQuote(list.first ?? ""))"
            }
            let arr = list.map(RepeatSubmit.jsonQuote).joined(separator: ",")
            return "\(RepeatSubmit.jsonQuote(key)):[\(arr)]"
        }
        return "{\(parts.joined(separator: ","))}"
    }

    // 提取 multipart 文本字段为 JSON 对象（按 part 出现顺序，剔除带 filename 的文件 part）
    private func multipartTextFieldsJson(_ req: Request) -> String {
        guard let buffer = req.body.data,
              let raw = buffer.getString(at: buffer.readerIndex, length: buffer.readableBytes),
              let boundary = RepeatSubmit.parseBoundary(req.headers.first(name: .contentType) ?? "") else { return "{}" }
        let delimiter = "--\(boundary)"
        var parts: [String] = []
        for segment in raw.components(separatedBy: delimiter) {
            let trimmed = segment.trimmingCharacters(in: CharacterSet(charactersIn: "\r\n"))
            if trimmed.isEmpty || trimmed == "--" { continue }
            guard let sepRange = segment.range(of: "\r\n\r\n") else { continue }
            let header = String(segment[segment.startIndex..<sepRange.lowerBound])
            let lowerHeader = header.lowercased()
            guard lowerHeader.contains("content-disposition") else { continue }
            // 带 filename 的是文件 part → 丢弃（对齐 Multer）
            if lowerHeader.contains("filename=") { continue }
            guard let name = RepeatSubmit.parseDispositionName(header) else { continue }
            let value = String(segment[sepRange.upperBound...]).trimmingCharacters(in: CharacterSet(charactersIn: "\r\n"))
            parts.append("\(RepeatSubmit.jsonQuote(name)):\(RepeatSubmit.jsonQuote(value))")
        }
        return "{\(parts.joined(separator: ","))}"
    }

    // 解析 JSON 后按 JS JSON.stringify 规则重序列化（精确等价 NestJS JSON.stringify(request.body)）：
    //   - 对象：保留 key 首次出现位置（不排序），重复 key 取末值（JS 对象语义，JSON.parse 后值覆盖）
    //   - 字符串：归一化 —— 解析 \uXXXX/\n 等转义为 UTF-16 code unit，再按 JS 规则重转义（含 lone surrogate）
    //   - 数字：解析为 Double 后按 JS Number→String 规则输出（1.0→1，-0→0，Infinity→null）
    //   - true/false/null 原样
    // 解析失败（截断/非法 JSON）返回 nil：上层据此完全跳过防重逻辑（对齐 NestJS body-parser 先于 guard，malformed 直接 400）
    static func canonicalizeJson(_ raw: String) -> String? {
        var parser = JSONCanon(Array(raw.utf16))
        guard let value = parser.parseValue(), parser.atEnd() else { return nil }
        return value
    }

    // JSON 字符串转义，逐字对齐 JS JSON.stringify：
    // 以 UTF-16 code unit 为单位，合法代理对输出真实字符，孤立 surrogate 保持 \uXXXX；
    // 转义 " \ 与控制字符；\b\f\n\r\t 用短形式，其余 <0x20 用 \uXXXX（小写 hex）；不转义 / 与非 ASCII。
    static func jsonQuote(_ s: String) -> String {
        jsonQuoteUTF16(Array(s.utf16))
    }

    // 以 UTF-16 code unit 语义转义，支持 lone surrogate（JS 字符串允许，Swift String 不允许直接承载）
    static func jsonQuoteUTF16(_ units: [UInt16]) -> String {
        var out = "\""
        var index = 0
        while index < units.count {
            let unit = units[index]
            switch unit {
            case 0x22: out += "\\\""
            case 0x5C: out += "\\\\"
            case 0x0A: out += "\\n"
            case 0x0D: out += "\\r"
            case 0x09: out += "\\t"
            case 0x08: out += "\\b"
            case 0x0C: out += "\\f"
            case 0x00..<0x20:
                out += String(format: "\\u%04x", unit)
            case 0xD800...0xDBFF:
                if index + 1 < units.count {
                    let low = units[index + 1]
                    if (0xDC00...0xDFFF).contains(low) {
                        let code = 0x10000 + ((UInt32(unit) - 0xD800) << 10) + (UInt32(low) - 0xDC00)
                        if let scalar = Unicode.Scalar(code) {
                            out.unicodeScalars.append(scalar)
                            index += 2
                            continue
                        }
                    }
                }
                out += String(format: "\\u%04x", unit)
            case 0xDC00...0xDFFF:
                out += String(format: "\\u%04x", unit)
            default:
                out.unicodeScalars.append(Unicode.Scalar(unit)!)
            }
            index += 1
        }
        out += "\""
        return out
    }

    // 从 Content-Type 头取 boundary 值
    static func parseBoundary(_ contentType: String) -> String? {
        guard let range = contentType.range(of: "boundary=") else { return nil }
        var b = String(contentType[range.upperBound...])
        if let semi = b.firstIndex(of: ";") { b = String(b[b.startIndex..<semi]) }
        b = b.trimmingCharacters(in: .whitespaces)
        if b.hasPrefix("\"") && b.hasSuffix("\"") && b.count >= 2 { b = String(b.dropFirst().dropLast()) }
        return b.isEmpty ? nil : b
    }

    // 从 Content-Disposition 头取 name="..." 值
    static func parseDispositionName(_ header: String) -> String? {
        guard let range = header.range(of: "name=\"") else { return nil }
        let rest = header[range.upperBound...]
        guard let end = rest.firstIndex(of: "\"") else { return nil }
        return String(rest[rest.startIndex..<end])
    }

    static func decodeQueryComponent(_ raw: String) -> String {
        raw.replacingOccurrences(of: "+", with: " ").removingPercentEncoding ?? raw
    }
}

// 保留 key 顺序的 JSON 递归下降 parser，解析即重序列化为 JS JSON.stringify 等价输出。
// 用 UTF-16 code unit 数组按位游标；字符串按 JS UTF-16 语义处理，支持 lone surrogate。
private struct JSONCanon {
    let s: [UInt16]
    var i = 0

    init(_ scalars: [UInt16]) { self.s = scalars }

    func atEnd() -> Bool {
        var j = i
        while j < s.count, isWhitespace(s[j]) { j += 1 }
        return j >= s.count
    }

    private func isWhitespace(_ c: UInt16) -> Bool { c == 0x20 || c == 0x09 || c == 0x0A || c == 0x0D }

    private mutating func skipWhitespace() { while i < s.count, isWhitespace(s[i]) { i += 1 } }

    private mutating func peek() -> UInt16? { i < s.count ? s[i] : nil }

    // 解析任意 JSON 值 → 规范化字符串片段
    mutating func parseValue() -> String? {
        skipWhitespace()
        guard let c = peek() else { return nil }
        switch c {
        case 0x7B: return parseObject()            // {
        case 0x5B: return parseArray()             // [
        case 0x22: return parseStringUnits().map { RepeatSubmit.jsonQuoteUTF16($0) } // "
        case 0x74: return parseLiteral("true")     // t
        case 0x66: return parseLiteral("false")    // f
        case 0x6E: return parseLiteral("null")     // n
        default: return parseNumber()
        }
    }

    private mutating func parseLiteral(_ lit: String) -> String? {
        for expected in lit.utf16 {
            guard i < s.count, s[i] == expected else { return nil }
            i += 1
        }
        return lit
    }

    // 对象：保留 key 首次出现位置 + 重复 key 取末值（逐字对齐 JS JSON.parse 语义：
    //   JSON.stringify(JSON.parse('{"a":1,"b":2,"a":3}')) === '{"a":3,"b":2}'）。
    //   用有序 key 列表记录首次位置，dict 记最新值，最后按首次顺序输出。
    private mutating func parseObject() -> String? {
        i += 1 // {
        var order: [JSONKey] = []             // key 首次出现顺序
        var values: [JSONKey: String] = [:]   // key → 规范化值片段（重复取末值）
        skipWhitespace()
        if peek() == 0x7D { i += 1; return "{}" } // }
        while true {
            skipWhitespace()
            guard peek() == 0x22, let keyUnits = parseStringUnits() else { return nil } // "
            let key = JSONKey(units: keyUnits)
            skipWhitespace()
            guard peek() == 0x3A else { return nil } // :
            i += 1
            guard let value = parseValue() else { return nil }
            if values[key] == nil { order.append(key) }
            values[key] = value
            skipWhitespace()
            guard let c = peek() else { return nil }
            if c == 0x2C { i += 1; continue } // ,
            if c == 0x7D { i += 1; break }    // }
            return nil
        }
        let parts = order.map { "\(RepeatSubmit.jsonQuoteUTF16($0.units)):\(values[$0]!)" }
        return "{\(parts.joined(separator: ","))}"
    }

    private mutating func parseArray() -> String? {
        i += 1 // [
        var parts: [String] = []
        skipWhitespace()
        if peek() == 0x5D { i += 1; return "[]" } // ]
        while true {
            guard let value = parseValue() else { return nil }
            parts.append(value)
            skipWhitespace()
            guard let c = peek() else { return nil }
            if c == 0x2C { i += 1; continue } // ,
            if c == 0x5D { i += 1; break }    // ]
            return nil
        }
        return "[\(parts.joined(separator: ","))]"
    }

    // 字符串字面量 → UTF-16 code unit 序列（保留 lone surrogate，解常见转义）
    private mutating func parseStringUnits() -> [UInt16]? {
        guard peek() == 0x22 else { return nil } // "
        i += 1
        var out: [UInt16] = []
        while i < s.count {
            let c = s[i]; i += 1
            if c == 0x22 { return out }   // "
            if c == 0x5C {                // \
                guard i < s.count else { return nil }
                let e = s[i]; i += 1
                switch e {
                case 0x22: out.append(0x22) // "
                case 0x5C: out.append(0x5C) // \
                case 0x2F: out.append(0x2F) // /
                case 0x6E: out.append(0x0A) // n
                case 0x74: out.append(0x09) // t
                case 0x72: out.append(0x0D) // r
                case 0x62: out.append(0x08) // b
                case 0x66: out.append(0x0C) // f
                case 0x75:                  // u
                    guard let unit = readHex4() else { return nil }
                    out.append(unit)
                default: return nil
                }
            } else {
                // JSON 规范：字符串内禁止裸控制字符（U+0000–U+001F），须转义；JSON.parse 会拒绝。严格对齐
                if c < 0x20 { return nil }
                out.append(c)
            }
        }
        return nil
    }

    private mutating func readHex4() -> UInt16? {
        guard i + 4 <= s.count else { return nil }
        var v: UInt16 = 0
        for _ in 0..<4 {
            let c = s[i]; i += 1
            let d: UInt16
            switch c {
            case 0x30...0x39: d = c - 0x30
            case 0x61...0x66: d = c - 0x61 + 10
            case 0x41...0x46: d = c - 0x41 + 10
            default: return nil
            }
            v = v &* 16 &+ d
        }
        return v
    }

    // 数字：严格按 JSON 数字文法消费（与 JSON.parse 同样拒绝 01/+1/1./.5/1.2.3/十六进制等），再 Double 化输出 JS 规范。
    // 文法 = -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?
    private mutating func parseNumber() -> String? {
        let start = i
        // 可选负号（JSON 不允许 +）
        if peek() == 0x2D { i += 1 } // -
        // 整数部分：单个 0，或 [1-9] 后跟若干数字（禁前导 0）
        guard let first = peek() else { return nil }
        if first == 0x30 {
            i += 1
        } else if first >= 0x31 && first <= 0x39 {
            i += 1
            while let c = peek(), c >= 0x30 && c <= 0x39 { i += 1 }
        } else {
            return nil
        }
        // 可选小数部分：'.' 后须至少一位数字
        if peek() == 0x2E {
            i += 1
            guard let d = peek(), d >= 0x30 && d <= 0x39 else { return nil }
            while let c = peek(), c >= 0x30 && c <= 0x39 { i += 1 }
        }
        // 可选指数部分：e/E [+/-]? 后须至少一位数字
        if let e = peek(), e == 0x65 || e == 0x45 {
            i += 1
            if let sign = peek(), sign == 0x2B || sign == 0x2D { i += 1 }
            guard let d = peek(), d >= 0x30 && d <= 0x39 else { return nil }
            while let c = peek(), c >= 0x30 && c <= 0x39 { i += 1 }
        }
        let lit = String(decoding: Array(s[start..<i]), as: UTF16.self)
        guard let d = Double(lit) else { return nil }
        return RepeatSubmit.jsNumberString(d)
    }
}

extension RepeatSubmit {
    // 复刻 JS Number→String：整数值去小数点（1.0→"1"），Infinity→null，科学计数法去多余前导 0 并统一小写 e。
    static func jsNumberString(_ d: Double) -> String {
        if !d.isFinite { return "null" }
        if d == 0 { return "0" }   // 兼容 -0 → "0"
        if d == d.rounded() && abs(d) < 1e21 {
            return String(format: "%.0f", d)
        }
        return normalizeExponent(String(d))
    }

    private static func normalizeExponent(_ raw: String) -> String {
        guard let e = raw.firstIndex(where: { $0 == "e" || $0 == "E" }) else { return raw }
        let mantissa = String(raw[..<e])
        var exponent = String(raw[raw.index(after: e)...])
        var sign = ""
        if let first = exponent.first, first == "+" || first == "-" {
            sign = String(first)
            exponent.removeFirst()
        }
        while exponent.count > 1 && exponent.first == "0" {
            exponent.removeFirst()
        }
        return "\(mantissa)e\(sign)\(exponent)"
    }
}

private struct JSONKey: Hashable {
    let units: [UInt16]
}
