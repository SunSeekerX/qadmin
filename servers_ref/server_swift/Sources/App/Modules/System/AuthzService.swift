import Vapor

// 数据权限 WHERE 片段生成（对齐 NestJS interceptors.ts DataScopeInterceptor.setDataScope / C# DataScopeFilter.BuildScope）。
// 控制器在列表端点内显式调用 buildDataScope，把返回片段交给 service 拼进 raw SQL 的 WHERE。
// 字节级复刻 NestJS 现状：
//   - admin 角色 → 跳过角色循环，兜底 (userAlias.user_id = userId) 自引用（非"无过滤"，这是 NestJS 现状）
//   - 非 admin 含 dataScope='1' → 返回 ""（不追加过滤 = 全部数据）
//   - 否则各角色按 dataScope OR 累加，最终为空再兜底自引用
//   - "" 语义 = 不追加过滤（对应 NestJS request.dataScope 未设置）
// SQL 注入防护：alias 走白名单正则校验；userId/deptId/roleId 均为 Int 不可注入。
enum AuthzService {
    private static let aliasPattern = try! NSRegularExpression(pattern: "^[a-z][a-z0-9_]*$", options: [.caseInsensitive])

    private static func isValidAlias(_ alias: String) -> Bool {
        let range = NSRange(alias.startIndex..., in: alias)
        return aliasPattern.firstMatch(in: alias, options: [], range: range) != nil
    }

    // 生成数据权限 WHERE 片段。返回空串表示不追加过滤。
    static func buildDataScope(_ req: Request, deptAlias: String = "dept", userAlias: String = "user") async throws -> String {
        let lang = req.requestLang
        let userId = try req.requireUser().userId

        // alias 白名单校验（防 SQL 注入）
        if !isValidAlias(deptAlias) || !isValidAlias(userAlias) {
            throw bizError("VALIDATION_FAILED", lang: lang)
        }

        // 角色对象缓存缺失 → 会话过期（对齐 NestJS rolesRaw === null）
        guard let roles = try await RedisService.roles(req.application.redis, userId: userId) else {
            throw bizError("SESSION_EXPIRED", lang: lang)
        }

        let isAdmin = roles.contains { $0.roleKey == "admin" }
        var sqlString = ""
        if !isAdmin {
            // dept_id 缓存缺失 → 会话过期（对齐 NestJS userDeptId === null）
            guard let deptIdStr = try await RedisService.deptId(req.application.redis, userId: userId) else {
                throw bizError("SESSION_EXPIRED", lang: lang)
            }
            let deptId = Int(deptIdStr)
            let hasDept = deptId != nil

            for role in roles {
                switch role.dataScope {
                case "1":
                    return "" // 全部数据权限：不追加过滤
                case "2":
                    sqlString += " OR \(deptAlias).dept_id IN ( SELECT dept_id FROM sys_role_dept WHERE role_id = \(role.roleId) )"
                case "3":
                    sqlString += hasDept ? " OR \(deptAlias).dept_id = \(deptId!)" : " OR \(userAlias).user_id = \(userId)"
                case "4":
                    sqlString += hasDept
                        ? " OR \(deptAlias).dept_id IN ( SELECT dept_id FROM sys_dept WHERE concat('.',mpath) like '%.\(deptId!).%')"
                        : " OR \(userAlias).user_id = \(userId)"
                case "5":
                    sqlString += " OR \(userAlias).user_id = \(userId)"
                default:
                    break
                }
            }
        }
        // fail-closed：非 admin 且无任何规则时只能看自己（admin 也走这里兜底，对齐 NestJS 现状）
        if sqlString.isEmpty {
            sqlString = " OR \(userAlias).user_id = \(userId)"
        }
        // 去掉首个 " OR " 前缀（4 个字符），包一层括号
        return "(" + String(sqlString.dropFirst(4)) + ")"
    }
}
