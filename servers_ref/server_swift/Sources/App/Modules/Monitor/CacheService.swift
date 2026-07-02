import Foundation
import Redis
import Vapor

// 缓存监控服务（对齐 NestJS mon_cache.service.ts）。
// 白名单类别见 MonCacheConstant；getKeys/clear 用 SCAN（禁 KEYS）；getValue 按 string/hash/set 类型取。
// 安全边界：cacheName/cacheKey 必须命中白名单，否则 FORBIDDEN（防绕过 UI 读/删运行态协同 key）。
enum CacheService {
    static func getNames() -> [MonCacheConstant.CacheCategory] {
        MonCacheConstant.cacheList
    }

    // 指定缓存名下键名列表（SCAN `${cacheName}:*`）
    static func getKeys(_ redis: RedisClient, cacheName: String, lang: String) async throws -> [String] {
        guard MonCacheConstant.isCacheName(cacheName) else { throw bizError("FORBIDDEN", lang: lang) }
        var result: [String] = []
        var cursor = 0
        repeat {
            let (next, keys) = try await redis.scan(startingFrom: cursor, matching: "\(cacheName):*", count: 100).get()
            cursor = next
            result.append(contentsOf: keys)
        } while cursor != 0
        return result
    }

    // 按 key 类型读值：hash→hgetall(JSON)、set→smembers、string→get
    static func getValue(_ redis: RedisClient, cacheName: String, cacheKey: String, lang: String) async throws -> CacheValueVO {
        guard MonCacheConstant.isCacheName(cacheName) else { throw bizError("FORBIDDEN", lang: lang) }
        guard MonCacheConstant.isCacheKey(cacheKey), cacheKey.hasPrefix(cacheName + ":") else { throw bizError("FORBIDDEN", lang: lang) }
        let keyType = try await redis.send(command: "TYPE", with: [RESPValue(from: cacheKey)]).get().string ?? "none"
        var value: AnyCodable = AnyCodable(NSNull())
        switch keyType {
        case "hash":
            let dict = try await redis.hgetall(from: RedisKey(cacheKey)).get()
            let plain = dict.mapValues { $0.string ?? "" }
            let data = (try? JSONSerialization.data(withJSONObject: plain)) ?? Data("{}".utf8)
            value = AnyCodable(String(data: data, encoding: .utf8) ?? "{}")
        case "set":
            let members = try await redis.smembers(of: RedisKey(cacheKey)).get()
            value = AnyCodable(members.map { $0.string ?? "" })
        case "string":
            if let s = try await redis.get(RedisKey(cacheKey), as: String.self).get() { value = AnyCodable(s) }
        default:
            value = AnyCodable(NSNull())
        }
        return CacheValueVO(cacheName: cacheName, cacheKey: cacheKey, cacheValue: value)
    }

    // 清理指定缓存名（边扫边删）
    static func clearCacheName(_ redis: RedisClient, cacheName: String, lang: String) async throws {
        guard MonCacheConstant.isCacheName(cacheName) else { throw bizError("FORBIDDEN", lang: lang) }
        try await clearByPrefix(redis, cacheName: cacheName)
    }

    static func clearCacheKey(_ redis: RedisClient, cacheKey: String, lang: String) async throws {
        guard MonCacheConstant.isCacheKey(cacheKey) else { throw bizError("FORBIDDEN", lang: lang) }
        _ = try await redis.delete([RedisKey(cacheKey)]).get()
    }

    // 清理全部白名单类别（仅 admin/captcha/sys，排除 workers/lock 运行态）
    static func clearCacheAll(_ redis: RedisClient) async throws {
        for category in MonCacheConstant.cacheList {
            try await clearByPrefix(redis, cacheName: category.cacheName)
        }
    }

    // redis 信息（缓存监控仪表盘）：自解析 INFO 文本
    static func getRedisInfo(_ redis: RedisClient) async throws -> RedisInfoVO {
        let parsed = try await RedisInfoUtil.info(redis)
        let dbSize = try await RedisInfoUtil.dbsize(redis)
        return RedisInfoVO(
            dbSize: dbSize,
            commandStats: [
                .init(name: "缓存命中成功", value: parsed["keyspace_hits"] ?? ""),
                .init(name: "缓存命中失败", value: parsed["keyspace_misses"] ?? ""),
            ],
            info: parsed
        )
    }

    private static func clearByPrefix(_ redis: RedisClient, cacheName: String) async throws {
        var cursor = 0
        repeat {
            let (next, keys) = try await redis.scan(startingFrom: cursor, matching: "\(cacheName):*", count: 100).get()
            cursor = next
            if !keys.isEmpty { _ = try await redis.delete(keys.map { RedisKey($0) }).get() }
        } while cursor != 0
    }
}

// Redis INFO 解析与基础信息（dashboard/cache 共用）
enum RedisInfoUtil {
    // INFO 文本 → 扁平字典（跳过 # 注释/空行，按首个冒号分隔）
    static func info(_ redis: RedisClient, section: String? = nil) async throws -> [String: String] {
        var args: [RESPValue] = []
        if let section { args.append(RESPValue(from: section)) }
        let raw = try await redis.send(command: "INFO", with: args).get().string ?? ""
        var result: [String: String] = [:]
        for line in raw.split(separator: "\n") {
            let trimmed = line.trimmingCharacters(in: .whitespacesAndNewlines)
            if trimmed.isEmpty || trimmed.hasPrefix("#") { continue }
            guard let idx = trimmed.firstIndex(of: ":") else { continue }
            let key = String(trimmed[trimmed.startIndex..<idx])
            let value = String(trimmed[trimmed.index(after: idx)...])
            result[key] = value
        }
        return result
    }

    static func dbsize(_ redis: RedisClient) async throws -> Int {
        try await redis.send(command: "DBSIZE", with: []).get().int ?? 0
    }
}

struct CacheValueVO: Content {
    var cacheName: String
    var cacheKey: String
    var cacheValue: AnyCodable
}

struct RedisCommandStat: Content {
    var name: String
    var value: String
}

struct RedisInfoVO: Content {
    var dbSize: Int
    var commandStats: [RedisCommandStat]
    var info: [String: String]
}
