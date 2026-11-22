import SQLKit
import Vapor

// Task-local scope follows async calls without sharing request state across tenants.
enum ProxyTenant {
    @TaskLocal static var owner: Int?
    @TaskLocal static var ignore = false
    @TaskLocal static var language = Env.shared.i18nDefaultLang

    static var id: Int { Env.shared.tenantEnable ? (owner ?? -1) : 0 }
    static var missing: BizError { bizError("NOT_FOUND", lang: language) }

    static func requiredId() throws -> Int {
        guard id >= 0 else { throw bizError("TENANT_MISSING", lang: language) }
        return id
    }

    static func and(_ alias: String = "") -> SQLQueryString {
        guard Env.shared.tenantEnable, !ignore else { return "" }
        var sql = SQLQueryString(stringLiteral: " AND " + (alias.isEmpty ? "" : alias + ".") + "tenant_id = ")
        sql += "\(bind: id)"
        return sql
    }

    static func tlsReadAnd() -> SQLQueryString {
        guard Env.shared.tenantEnable, !ignore else { return "" }
        return " AND (tenant_id = \(bind: id) OR (tenant_id = 0 AND is_builtin = 1))"
    }
}

struct ProxyTenantMiddleware: AsyncMiddleware {
    func respond(to request: Request, chainingTo next: AsyncResponder) async throws -> Response {
        if Env.shared.tenantEnable, request.currentTenantId == nil {
            throw bizError("TENANT_MISSING", lang: request.requestLang)
        }
        return try await ProxyTenant.$owner.withValue(request.currentTenantId) {
            try await ProxyTenant.$language.withValue(request.requestLang) {
                try await next.respond(to: request)
            }
        }
    }
}
