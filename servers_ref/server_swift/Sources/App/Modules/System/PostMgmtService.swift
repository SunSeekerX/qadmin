import SQLKit
import Vapor

// 岗位管理服务（CRUD）。raw SQL，显式列别名。逐字对齐 NestJS sys_post.service.ts。
// 租户隔离（SysPost 继承 TenantBaseEntity）：列表/详情/删除按当前租户过滤，新增写当前租户号，编辑沿用原租户号。
// 岗位编码排重（findByPostCode，按租户）。
enum PostMgmtService {
    static func list(_ req: Request, _ dto: ReqSysPostList) async throws -> (rows: [SysPostFullVO], total: Int) {
        let sql = req.sql
        let tenantId = req.currentTenantId
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let postCode = dto.postCode, !postCode.isEmpty { whereFrag += " AND post_code LIKE \(bind: "%\(postCode)%")" }
        if let postName = dto.postName, !postName.isEmpty { whereFrag += " AND post_name LIKE \(bind: "%\(postName)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }
        whereFrag += SqlUtil.tenantAnd("sys_post", tenantId)

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_post"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT post_id AS postId, post_code AS postCode, post_name AS postName, post_sort AS postSort,
                   status, create_by AS createBy, create_time AS createTime, remark
            FROM sys_post
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY post_sort ASC, create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysPostFullVO.self)
        return (rows, total)
    }

    static func findById(_ req: Request, postId: Int) async throws -> SysPostFullVO? {
        var query: SQLQueryString = """
            SELECT post_id AS postId, post_code AS postCode, post_name AS postName, post_sort AS postSort,
                   status, create_by AS createBy, create_time AS createTime, remark
            FROM sys_post WHERE post_id = \(bind: postId)
            """
        query += SqlUtil.tenantAnd("sys_post", req.currentTenantId)
        query += " LIMIT 1"
        return try await req.sql.raw(query).first(decoding: SysPostFullVO.self)
    }

    // 新增/编辑：新增时校验岗位编码排重（对齐 controller add 的 findByPostCode 前置校验）
    static func addOrUpdate(_ req: Request, _ dto: ReqAddSysPost, operatorName: String) async throws {
        let sql = req.sql
        let tenantId = req.currentTenantId
        let now = utcNowString()
        if let postId = dto.postId {
            guard try await findById(req, postId: postId) != nil else { throw apiError("岗位不存在或不属于当前租户") }
            var update: SQLQueryString = "UPDATE sys_post SET post_code = \(bind: dto.postCode), post_name = \(bind: dto.postName), post_sort = \(bind: dto.postSort), status = \(bind: dto.status), update_by = \(bind: operatorName), update_time = \(bind: now)"
            if let remark = dto.remark { update += ", remark = \(bind: remark)" }
            update += " WHERE post_id = \(bind: postId)"
            update += SqlUtil.tenantAnd("sys_post", tenantId)
            _ = try await sql.raw(update).all()
        } else {
            if try await existsPostCode(sql, postCode: dto.postCode, tenantId: tenantId) {
                throw apiError("岗位编码已存在，请更换")
            }
            let tid = tenantId ?? 0
            let insert: SQLQueryString = """
                INSERT INTO sys_post (post_code, post_name, post_sort, status, create_by, update_by, create_time, update_time, remark, tenant_id)
                VALUES (\(bind: dto.postCode), \(bind: dto.postName), \(bind: dto.postSort), \(bind: dto.status),
                        \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: dto.remark ?? ""), \(bind: tid))
                """
            _ = try await sql.raw(insert).all()
        }
    }

    static func delete(_ req: Request, postIds: [Int]) async throws {
        if postIds.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM sys_post WHERE post_id IN ("
        del += SqlUtil.inList(postIds)
        del += ")"
        del += SqlUtil.tenantAnd("sys_post", req.currentTenantId)
        _ = try await req.sql.raw(del).all()
    }

    private static func existsPostCode(_ sql: SQLDatabase, postCode: String, tenantId: Int?) async throws -> Bool {
        var query: SQLQueryString = "SELECT post_id AS postId FROM sys_post WHERE post_code = \(bind: postCode)"
        query += SqlUtil.tenantAnd("sys_post", tenantId)
        query += " LIMIT 1"
        return try await sql.raw(query).first() != nil
    }
}
