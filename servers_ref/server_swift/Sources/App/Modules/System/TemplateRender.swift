import Foundation

// 模板渲染纯函数：{key} → params[key]，缺失保留占位（对齐 NestJS render / cpp render）。
// mail/sms/notify 模板共用。
enum TemplateRender {
    static func render(_ content: String, _ params: [String: String]?) -> String {
        guard let params, !params.isEmpty else { return content }
        var out = ""
        var iter = content.startIndex
        let end = content.endIndex
        while iter < end {
            let ch = content[iter]
            if ch == "{" {
                // 找匹配的 }
                if let close = content[iter...].firstIndex(of: "}") {
                    let keyStart = content.index(after: iter)
                    let key = String(content[keyStart..<close])
                    // \w+：仅字母数字下划线才视为占位（对齐 /\{(\w+)\}/）
                    if !key.isEmpty && key.allSatisfy({ $0.isLetter || $0.isNumber || $0 == "_" }) {
                        out += params[key] ?? "{\(key)}"
                        iter = content.index(after: close)
                        continue
                    }
                }
            }
            out.append(ch)
            iter = content.index(after: iter)
        }
        return out
    }
}
