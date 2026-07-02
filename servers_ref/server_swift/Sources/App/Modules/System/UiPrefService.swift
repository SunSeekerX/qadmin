import SQLKit
import Vapor

// 个人 UI 偏好服务（分页挡位偏好）。单表 sys_ui_pref（user_id 唯一），登录用户存 DB 跨设备生效。
// 逐字对齐 NestJS sys_ui_pref.service.ts：pagination 列存 JSON {位置key: pageSize}，读-改-写整张映射。
enum UiPrefService {
    // 读取用户分页偏好映射 {位置key: pageSize}
    static func getPagination(_ req: Request, userId: Int) async throws -> [String: Int] {
        let query: SQLQueryString = "SELECT pagination FROM sys_ui_pref WHERE user_id = \(bind: userId) LIMIT 1"
        guard let row = try await req.sql.raw(query).first(),
              let json = try? row.decode(column: "pagination", as: String.self),
              let data = json.data(using: .utf8),
              let map = try? JSONDecoder().decode([String: Int].self, from: data) else {
            return [:]
        }
        return map
    }

    // 保存单个位置选择的 pageSize（读-改-写整张 JSON 映射）
    static func setPagination(_ req: Request, userId: Int, key: String, size: Int) async throws {
        let sql = req.sql
        let now = utcNowString()
        let existQuery: SQLQueryString = "SELECT pagination FROM sys_ui_pref WHERE user_id = \(bind: userId) LIMIT 1"
        guard let row = try await sql.raw(existQuery).first() else {
            let json = encode([key: size])
            let insert: SQLQueryString = "INSERT INTO sys_ui_pref (user_id, pagination, create_time, update_time) VALUES (\(bind: userId), \(bind: json), \(bind: now), \(bind: now))"
            _ = try await sql.raw(insert).all()
            return
        }
        var map: [String: Int] = [:]
        if let json = try? row.decode(column: "pagination", as: String.self),
           let data = json.data(using: .utf8),
           let parsed = try? JSONDecoder().decode([String: Int].self, from: data) {
            map = parsed
        }
        map[key] = size
        let json = encode(map)
        _ = try await sql.raw("UPDATE sys_ui_pref SET pagination = \(bind: json), update_time = \(bind: now) WHERE user_id = \(bind: userId)").all()
    }

    // config 表分页挡位 JSON（pagination_page_sizes_admin）→ [Int]；DB 边界，解析失败/非法返回 nil（前端默认挡位兜底）
    static func parsePageSizes(_ configValue: String) -> [Int]? {
        guard let data = configValue.data(using: .utf8),
              let parsed = try? JSONDecoder().decode([Int].self, from: data),
              !parsed.isEmpty, parsed.allSatisfy({ $0 > 0 }) else {
            return nil
        }
        return parsed
    }

    private static func encode(_ map: [String: Int]) -> String {
        (try? String(data: JSONEncoder().encode(map), encoding: .utf8)) ?? "{}"
    }
}
