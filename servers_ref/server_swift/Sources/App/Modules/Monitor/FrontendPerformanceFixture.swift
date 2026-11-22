import Foundation
import Redis
import Vapor

// Explicit loopback test process. Authentication identity is substituted; real permission/platform guards remain.
struct FrontendPerformanceFixtureIdentity: AsyncMiddleware {
    func respond(to req:Request,chainingTo next:AsyncResponder) async throws ->Response {
        let token=req.headers.bearerAuthorization?.token ?? ""
        let id:Int,tenant:Int
        switch token {case "fixture-admin":id=42;tenant=0;case "fixture-read":id=43;tenant=0;case "fixture-tenant":id=45;tenant=2;default:id=44;tenant=0}
        req.authedUser=AuthedUser(userId:id,tenantId:tenant,token:token)
        req.logger.debug("Frontend fixture identity userId=\(id),tenantId=\(tenant)")
        return try await next.respond(to:req)
    }
}
enum FrontendPerformanceFixture {
    static func routes(_ app:Application) throws {
        let env=Env.shared
        let allowedHost=env.frontendFixtureContainer ? "host.docker.internal" : "127.0.0.1"
        guard env.isDev,env.dbHost==allowedHost,env.dbDatabase.contains("frontend")||env.dbDatabase.contains("fixture"),env.redisHost==allowedHost else {throw Abort(.forbidden,reason:"fixture需要独立本地数据库")}
        app.http.server.configuration.hostname=env.frontendFixtureContainer ? "0.0.0.0" : "127.0.0.1"
        let api=app.grouped("api-swift")
        api.on(.POST,"monitor","frontend","events",body:.collect(maxSize:"64kb"),use:FrontendPerformanceController.ingest)
        try api.grouped(FrontendPerformanceFixtureIdentity()).register(collection:FrontendPerformanceController())
        app.get("fixture","ping"){req async throws -> [String:Bool] in
            for (id,permissions) in [(42,["monitor:frontend:list","monitor:frontend:edit"]),(43,["monitor:frontend:list"]),(44,[]),(45,["monitor:frontend:list","monitor:frontend:edit"])] {
                let encoded=try FrontendPerformanceService.json(permissions)
                _ = try await req.redis.set(RedisKey(RedisKeys.adminPermissions(id)),to:encoded).get()
                guard try await RedisService.permissions(req.application.redis,userId:id)==permissions else{throw Abort(.serviceUnavailable,reason:"fixture权限读写未一致")}
            }
            return ["ready":true]
        }
        app.post("fixture","maintain"){req async throws ->DataResponse<Bool> in try await FrontendPerformanceService.shared.maintain(req.application);return DataResponse(true)}
        app.post("fixture","rebuild"){req async throws ->DataResponse<Bool> in try await FrontendPerformanceService.shared.rebuild(req.application);return DataResponse(true)}
        app.post("fixture","cleanup"){req async throws ->DataResponse<Bool> in try await FrontendPerformanceService.shared.cleanup(req.application);return DataResponse(true)}
    }
}
