import SQLKit
import Vapor

// 通知公告管理服务（CRUD）。raw SQL，显式列别名。逐字对齐 NestJS sys_notice.service.ts。
// 租户隔离（SysNotice 继承 TenantBaseEntity）：列表/详情/删除按当前租户过滤，新增写当前租户号，编辑沿用原租户号。
// 列表不返回正文 notice_content（对齐 NestJS select 未含 noticeContent），详情返回。
enum NoticeMgmtService {
    static func list(_ req: Request, _ dto: ReqSysNoticeList) async throws -> (rows: [SysNoticeVO], total: Int) {
        let sql = req.sql
        let tenantId = req.currentTenantId
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let noticeTitle = dto.noticeTitle, !noticeTitle.isEmpty { whereFrag += " AND notice_title LIKE \(bind: "%\(noticeTitle)%")" }
        if let createBy = dto.createBy, !createBy.isEmpty { whereFrag += " AND create_by LIKE \(bind: "%\(createBy)%")" }
        if let noticeType = dto.noticeType, !noticeType.isEmpty { whereFrag += " AND notice_type = \(bind: noticeType)" }
        whereFrag += SqlUtil.tenantAnd("sys_notice", tenantId)

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_notice"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT notice_id AS noticeId, notice_title AS noticeTitle, notice_type AS noticeType,
                   status, create_by AS createBy, create_time AS createTime
            FROM sys_notice
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY notice_id DESC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysNoticeVO.self)
        return (rows, total)
    }

    static func findById(_ req: Request, noticeId: Int) async throws -> SysNoticeVO? {
        var query: SQLQueryString = """
            SELECT notice_id AS noticeId, notice_title AS noticeTitle, notice_type AS noticeType,
                   notice_content AS noticeContent, status, create_by AS createBy, create_time AS createTime, remark
            FROM sys_notice WHERE notice_id = \(bind: noticeId)
            """
        query += SqlUtil.tenantAnd("sys_notice", req.currentTenantId)
        query += " LIMIT 1"
        return try await req.sql.raw(query).first(decoding: SysNoticeVO.self)
    }

    static func addOrUpdate(_ req: Request, _ dto: ReqAddSysNotice, operatorName: String) async throws {
        let sql = req.sql
        let tenantId = req.currentTenantId
        let now = utcNowString()
        if let noticeId = dto.noticeId {
            guard try await findById(req, noticeId: noticeId) != nil else { throw apiError("公告不存在或不属于当前租户") }
            var update: SQLQueryString = "UPDATE sys_notice SET notice_title = \(bind: dto.noticeTitle), notice_type = \(bind: dto.noticeType), notice_content = \(bind: dto.noticeContent), status = \(bind: dto.status ?? "0"), update_by = \(bind: operatorName), update_time = \(bind: now)"
            if let remark = dto.remark { update += ", remark = \(bind: remark)" }
            update += " WHERE notice_id = \(bind: noticeId)"
            update += SqlUtil.tenantAnd("sys_notice", tenantId)
            _ = try await sql.raw(update).all()
        } else {
            let tid = tenantId ?? 0
            let insert: SQLQueryString = """
                INSERT INTO sys_notice (notice_title, notice_type, notice_content, status, create_by, update_by, create_time, update_time, remark, tenant_id)
                VALUES (\(bind: dto.noticeTitle), \(bind: dto.noticeType), \(bind: dto.noticeContent), \(bind: dto.status ?? "0"),
                        \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: dto.remark ?? ""), \(bind: tid))
                """
            _ = try await sql.raw(insert).all()
        }
    }

    static func delete(_ req: Request, noticeIds: [Int]) async throws {
        if noticeIds.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM sys_notice WHERE notice_id IN ("
        del += SqlUtil.inList(noticeIds)
        del += ")"
        del += SqlUtil.tenantAnd("sys_notice", req.currentTenantId)
        _ = try await req.sql.raw(del).all()
    }
}
