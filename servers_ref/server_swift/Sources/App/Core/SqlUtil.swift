import SQLKit

// raw SQL 拼接小工具（RBAC service 共用）。绑定值用 SQLQueryString `\(bind:)` 防注入；
// IN 列表逐项绑定；tenant 片段按当前请求租户号追加（值为 Int 不可注入）。
enum SqlUtil {
    // [Int] → 绑定的 IN 列表片段：`\(bind:),\(bind:),...`（空数组调用方需自行避免）
    static func inList(_ ids: [Int]) -> SQLQueryString {
        var frag: SQLQueryString = ""
        for (index, id) in ids.enumerated() {
            frag += index == 0 ? "\(bind: id)" : ", \(bind: id)"
        }
        return frag
    }

    // tenant 过滤片段：`AND <alias>.tenant_id = <id>`；tenantId 为 nil（多租户关闭）时空片段
    static func tenantAnd(_ alias: String, _ tenantId: Int?) -> SQLQueryString {
        guard let tenantId else { return "" }
        var frag: SQLQueryString = " AND "
        frag += SQLQueryString(stringLiteral: alias)
        frag += ".tenant_id = \(bind: tenantId)"
        return frag
    }
}
