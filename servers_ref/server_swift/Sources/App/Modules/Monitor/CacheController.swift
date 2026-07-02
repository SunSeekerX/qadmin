import Vapor

// 缓存监控控制器（monitor/cache）。端点路径/权限串逐字对齐 NestJS mon_cache.controller.ts。
struct CacheController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let cache = routes.grouped("monitor", "cache")
        let read = cache.grouped(RequiresPermissions(["monitor:cache:list"]))
        let remove = cache.grouped(RequiresPermissions(["monitor:cache:remove"]))

        read.get(use: getRedisInfo)
        read.get("getNames", use: getNames)
        read.get("getKeys", ":cacheName", use: getKeys)
        read.get("getValue", ":cacheName", ":cacheKey", use: getValue)
        remove.delete("clearCacheName", ":cacheName", use: clearCacheName)
        remove.delete("clearCacheAll", use: clearCacheAll)
        remove.delete("clearCacheKey", ":cacheKey", use: clearCacheKey)
    }

    func getRedisInfo(_ req: Request) async throws -> DataResponse<RedisInfoVO> {
        DataResponse(try await CacheService.getRedisInfo(req.application.redis))
    }

    func getNames(_ req: Request) async throws -> DataResponse<[MonCacheConstant.CacheCategory]> {
        DataResponse(CacheService.getNames())
    }

    func getKeys(_ req: Request) async throws -> DataResponse<[String]> {
        guard let cacheName = req.parameters.get("cacheName") else { throw apiError("参数错误") }
        return DataResponse(try await CacheService.getKeys(req.application.redis, cacheName: cacheName, lang: req.requestLang))
    }

    func getValue(_ req: Request) async throws -> DataResponse<CacheValueVO> {
        guard let cacheName = req.parameters.get("cacheName"), let cacheKey = req.parameters.get("cacheKey") else { throw apiError("参数错误") }
        return DataResponse(try await CacheService.getValue(req.application.redis, cacheName: cacheName, cacheKey: cacheKey, lang: req.requestLang))
    }

    func clearCacheName(_ req: Request) async throws -> OkResponse {
        guard let cacheName = req.parameters.get("cacheName") else { throw apiError("参数错误") }
        try await CacheService.clearCacheName(req.application.redis, cacheName: cacheName, lang: req.requestLang)
        return OkResponse()
    }

    func clearCacheKey(_ req: Request) async throws -> OkResponse {
        guard let cacheKey = req.parameters.get("cacheKey") else { throw apiError("参数错误") }
        try await CacheService.clearCacheKey(req.application.redis, cacheKey: cacheKey, lang: req.requestLang)
        return OkResponse()
    }

    func clearCacheAll(_ req: Request) async throws -> OkResponse {
        try await CacheService.clearCacheAll(req.application.redis)
        return OkResponse()
    }
}
