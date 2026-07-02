import Foundation
import Redis
import Vapor

// Worker 注册聚合查询（对齐 NestJS mon_worker_registry.service.ts 的只读部分）。
// 注册/心跳由 WorkerRegistry 负责（本端不重建）；此处仅聚合 qadmin:workers 跨语言在线 worker。
// 在线判定：HGETALL workers → 各 wid 的 heartbeat key 是否存在；不在则惰性 HDEL 清理。
// 进程快照（process metrics）本端暂未采集，metrics 返回各 wid 对应快照（缺失为 null）。
enum WorkerQueryService {
    // 在线 worker id 列表（心跳存在判定 + 惰性清理过期注册项）
    static func onlineWorkerIds(_ redis: RedisClient) async throws -> [String] {
        let all = try await redis.hgetall(from: RedisKey(RedisKeys.workers)).get()
        let wids = Array(all.keys)
        if wids.isEmpty { return [] }
        var result: [String] = []
        for wid in wids {
            let exists = try await redis.exists([RedisKey(RedisKeys.workerHeartbeat(wid))]).get()
            if exists > 0 {
                result.append(wid)
            } else {
                // 惰性清理：心跳过期的注册项移除
                _ = try? await redis.hdel(wid, from: RedisKey(RedisKeys.workers)).get()
            }
        }
        return result
    }

    // worker 列表（仅在线，解码注册 JSON；JSON 损坏跳过，是系统边界）
    static func workerList(_ redis: RedisClient) async throws -> [WorkerInfoVO] {
        let all = try await redis.hgetall(from: RedisKey(RedisKeys.workers)).get()
        let onlineSet = Set(try await onlineWorkerIds(redis))
        var result: [WorkerInfoVO] = []
        for (wid, value) in all where onlineSet.contains(wid) {
            guard let raw = value.string, let data = raw.data(using: .utf8),
                  let info = try? JSONDecoder().decode(WorkerRegInfo.self, from: data) else {
                continue
            }
            result.append(WorkerInfoVO(id: wid, lang: info.lang, pid: info.pid, hostname: info.hostname, startedAt: info.startedAt))
        }
        return result
    }

    // 聚合所有在线 worker 的 process 快照 → { workers, metrics, slots }（对齐 NestJS getAllWorkerMetrics）
    static func allWorkerMetrics(_ redis: RedisClient) async throws -> WorkerMetricsResult {
        let workers = try await workerList(redis)
        if workers.isEmpty { return WorkerMetricsResult(workers: [], metrics: [:], slots: [:]) }

        var metrics: [String: AnyCodable] = [:]
        var slots: [String: WorkerSlots] = [:]
        var workerEntries: [WorkerMetricsEntry] = []
        for worker in workers {
            let snapRaw = try await redis.get(RedisKey(RedisKeys.workerSnapshot(worker.id, "process")), as: String.self).get()
            // Redis 反序列化边界：防损坏 JSON 拖垮整个聚合
            var parsed: AnyCodable? = nil
            if let snapRaw, let data = snapRaw.data(using: .utf8) {
                parsed = try? JSONDecoder().decode(AnyCodable.self, from: data)
            }
            // 缺失/损坏快照按 null 透传（对齐 NestJS metrics[wid] = null）
            metrics[worker.id] = parsed ?? AnyCodable(NSNull())
            workerEntries.append(WorkerMetricsEntry(id: worker.id, lang: worker.lang, pid: worker.pid,
                                                    hostname: worker.hostname, startedAt: worker.startedAt,
                                                    hasMetrics: parsed != nil, hasSlots: false))
            slots[worker.id] = WorkerSlots(totalConcurrent: 0, totalWaiting: 0)
        }
        return WorkerMetricsResult(workers: workerEntries, metrics: metrics, slots: slots)
    }
}

// qadmin:workers 注册项 JSON（跨语言契约：lang/pid/hostname/startedAt/lastHeartbeat）
private struct WorkerRegInfo: Codable {
    var lang: String
    var pid: Int
    var hostname: String
    var startedAt: String
    var lastHeartbeat: String?
}

struct WorkerMetricsEntry: Content {
    var id: String
    var lang: String
    var pid: Int
    var hostname: String
    var startedAt: String
    var hasMetrics: Bool
    var hasSlots: Bool
}

struct WorkerSlots: Content {
    var totalConcurrent: Int
    var totalWaiting: Int
}

struct WorkerMetricsResult: Content {
    var workers: [WorkerMetricsEntry]
    var metrics: [String: AnyCodable]
    var slots: [String: WorkerSlots]
}

// 任意 JSON 透传（worker 进程快照结构跨语言不固定，按系统边界原样转发给前端）
struct AnyCodable: Codable {
    let value: Any

    init(_ value: Any) { self.value = value }

    init(from decoder: Decoder) throws {
        let container = try decoder.singleValueContainer()
        if let v = try? container.decode(Bool.self) { value = v }
        else if let v = try? container.decode(Int.self) { value = v }
        else if let v = try? container.decode(Double.self) { value = v }
        else if let v = try? container.decode(String.self) { value = v }
        else if let v = try? container.decode([AnyCodable].self) { value = v.map { $0.value } }
        else if let v = try? container.decode([String: AnyCodable].self) { value = v.mapValues { $0.value } }
        else if container.decodeNil() { value = NSNull() }
        else { value = NSNull() }
    }

    func encode(to encoder: Encoder) throws {
        var container = encoder.singleValueContainer()
        switch value {
        case let v as Bool: try container.encode(v)
        case let v as Int: try container.encode(v)
        case let v as Double: try container.encode(v)
        case let v as String: try container.encode(v)
        case let v as [Any]: try container.encode(v.map { AnyCodable($0) })
        case let v as [String: Any]: try container.encode(v.mapValues { AnyCodable($0) })
        default: try container.encodeNil()
        }
    }
}

// Content 一致性：让 AnyCodable 可直接作 DataResponse/OptionalDataResponse 的 data 与端点返回体
extension AnyCodable: Content {}
