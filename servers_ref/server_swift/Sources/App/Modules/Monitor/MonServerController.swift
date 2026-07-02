import Vapor

// 服务监控控制器（monitor/server）。端点路径/权限串逐字对齐 NestJS mon_server.controller.ts。
struct MonServerController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        routes.grouped("monitor")
            .grouped(RequiresPermissions(["monitor:server:query"]))
            .get("server", use: data)
    }

    func data(_ req: Request) async throws -> DataResponse<ServerDataVO> {
        let server = ServerService.shared
        let cpu = await server.getCpu()
        let vo = ServerDataVO(cpu: cpu, mem: server.getMem(), sys: server.getSys(),
                              sysFiles: server.getSysFiles(), node: server.getNode())
        return DataResponse(vo)
    }
}
