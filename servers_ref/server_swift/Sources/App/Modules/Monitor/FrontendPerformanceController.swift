import Foundation
import Redis
import Vapor

extension FrontendPerformanceValidationError: AbortError {
    var status:HTTPResponseStatus{.badRequest}
    var reason:String{switch self{case .invalid(let message):return message}}
}

struct FrontendPerformanceController: RouteCollection {
    static func query(_ req:Request)throws->[String:String]{
        var values:[String:String]=[:]
        for key in ["project","app","environment","route","action","metric","release","device","browser","pageSize","sampleClass","hours","page","limit","sort","order","state"]{if let value:String=try? req.query.get(at:key){values[key]=value}}
        return try FrontendPerformanceRules.query(values)
    }
    static func response(_ data:Any) throws->Response {
        let response=Response(status:.ok);response.headers.contentType = .json
        response.body = .init(data:try JSONSerialization.data(withJSONObject:["code":200,"data":data]))
        return response
    }
    static func decode(_ data:ByteBuffer?) throws->[String:Any] {
        guard let data else{throw Abort(.badRequest,reason:"缺少JSON")}
        let decoded:Any
        do{decoded=try JSONSerialization.jsonObject(with:Data(buffer:data))}catch{throw Abort(.badRequest,reason:"JSON格式无效")}
        guard let value=decoded as? [String:Any] else{throw Abort(.badRequest,reason:"JSON须为对象")};return value
    }
    func boot(routes: RoutesBuilder) throws {
        let read = routes.grouped("monitor","frontend").grouped(PlatformAdminGuard(),RequiresPermissions(["monitor:frontend:list"]))
        read.get("config") { req async throws -> Response in try Self.response(await FrontendPerformanceService.shared.config(req.application,fresh:true)) }
        read.get("summary") { req async throws -> Response in try Self.response(await FrontendPerformanceService.shared.summary(req.application,Self.query(req))) }
        read.get("events") { req async throws -> Response in try Self.response(await FrontendPerformanceService.shared.events(req.application,Self.query(req))) }
        read.get("alerts") { req async throws -> Response in try Self.response(await FrontendPerformanceService.shared.alertHistory(req.application,Self.query(req))) }
        routes.grouped("monitor","frontend").grouped(PlatformAdminGuard(),RequiresPermissions(["monitor:frontend:edit"])).put("config") { req async throws -> Response in
            let value=try Self.decode(req.body.data)
            return try Self.response(await FrontendPerformanceService.shared.saveConfig(req.application,value))
        }
    }
    static func ingest(_ req:Request) async throws -> Response {
        guard req.headers.contentType?.type == "application",req.headers.contentType?.subType == "json" else{throw Abort(.unsupportedMediaType)}
        let ip=req.remoteAddress?.ipAddress ?? "unknown",suffix="ingest:"+FrontendPerformanceService.hash(ip)
        let rate=try await FrontendPerformanceService.shared.eval(req.application,"local n=redis.call('INCR',KEYS[1]);if n==1 then redis.call('EXPIRE',KEYS[1],60) end;return n",[suffix]).int ?? 0
        guard rate<=120 else{throw Abort(.tooManyRequests)}
        guard let data=req.body.data,data.readableBytes<=65536 else{throw Abort(.badRequest)}
        let value=try Self.decode(data)
        return try Self.response(await FrontendPerformanceService.shared.ingest(req.application,value,origin:req.headers.first(name:.origin) ?? "",own:FrontendPerformanceCors.own(req)))
    }
}
struct FrontendPerformanceCors: AsyncMiddleware {
    static func own(_ req:Request)->String {
        let peer=req.remoteAddress?.ipAddress ?? "",trusted=peer=="127.0.0.1" || peer=="::1"
        let forwarded=trusted ? req.headers.first(name:"X-Forwarded-Proto")?.split(separator:",").first.map{String($0).trimmingCharacters(in:.whitespaces)} : nil
        let scheme=forwarded.flatMap{["http","https"].contains($0) ? $0 : nil} ?? req.url.scheme ?? "http"
        return scheme+"://"+(req.headers.first(name:.host) ?? "")
    }
    func respond(to req:Request,chainingTo next:AsyncResponder) async throws ->Response {
        guard req.url.path.hasSuffix("/monitor/frontend/events"),[HTTPMethod.POST,.OPTIONS].contains(req.method) else{return try await next.respond(to:req)}
        let origin=req.headers.first(name:.origin) ?? "",c=try await FrontendPerformanceService.shared.config(req.application)
        guard FrontendPerformanceRules.originAllowed(c,project:nil,supplied:origin,own:Self.own(req)) else{throw Abort(.forbidden,reason:"来源未开启前端性能采集")}
        let response:Response
        if req.method == .OPTIONS {response=Response(status:.noContent)}else{response=try await next.respond(to:req)}
        response.headers.replaceOrAdd(name:.accessControlAllowOrigin,value:origin)
        response.headers.replaceOrAdd(name:.accessControlAllowMethods,value:"POST, OPTIONS")
        response.headers.replaceOrAdd(name:.accessControlAllowHeaders,value:"Content-Type")
        response.headers.replaceOrAdd(name:.accessControlMaxAge,value:"600")
        response.headers.replaceOrAdd(name:.vary,value:"Origin")
        return response
    }
}
final class FrontendPerformanceLifecycle: LifecycleHandler,@unchecked Sendable {
    private var task:Task<Void,Never>?
    func didBoot(_ app:Application) throws {
        guard !Env.shared.frontendMaintenanceDisabled else{return}
        task=Task{while !Task.isCancelled{do{try await Task.sleep(nanoseconds:10_000_000_000);try Task.checkCancellation();try await FrontendPerformanceService.shared.maintain(app)}catch is CancellationError{return}catch{app.logger.report(error:error)}}}
    }
    func shutdown(_ app:Application){task?.cancel();task=nil}
}
