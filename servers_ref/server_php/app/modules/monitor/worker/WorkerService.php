<?php

namespace app\modules\monitor\worker;

use support\Redis;
use app\common\RedisKeys;

// Worker 监控读侧服务（对齐 Go monitor_service.go 的 GetWorkerList/GetAllWorkerMetrics/GetWorkerTrends
// 与 server_py mon_worker_service.py，写侧见 app\process\WorkerRegistry）。
//
// 关键架构差异（与 Go 单进程不同）：
// 读端口运行在 HTTP worker 进程，与写侧的 worker_registry 常驻进程是不同进程，
// 因此读端没有进程内的趋势环、也没有"自身"已注册的 workerId（HTTP 进程 PID 与注册进程 PID 不同）。
// 故一切都从 Redis 聚合——本节点自身的快照也是从 Redis 读（写侧已把自身写进 qadmin:workers + 快照），
// 与 Python 读侧同构（Python 读 self 也是从 Redis 读 :snapshot:trends）。
//
// 读的 key：
//   Hash qadmin:workers           field=workerId value=JSON{lang,pid,hostname,startedAt[,lastHeartbeat]}
//   qadmin:worker:{id}:heartbeat  在线判定（EXISTS 即在线，过期即僵尸，惰性清理）
//   qadmin:worker:{id}:snapshot:process  进程指标快照
//   qadmin:worker:{id}:snapshot:trends   趋势快照 {eventLoop,memory,mysqlPool}
//   qadmin:worker:{id}:snapshot:slots    并发槽快照（PHP 端不写，远端可能有；归一为 totalConcurrent/totalWaiting）
class WorkerService
{
    // 在线 worker 列表（HGETALL workers，按心跳存活过滤，惰性清理僵尸 + 其快照）
    // 返回 WorkerInfoEntry 形态 [{id,lang,pid,hostname,startedAt,lastHeartbeat,isOnline}]（对齐 Go GetAllWorkers）
    private static function onlineWorkers(): array
    {
        $all = Redis::hgetall(RedisKeys::WORKERS) ?: [];
        $result = [];
        foreach ($all as $workerId => $infoJson) {
            // 心跳 key 存在即在线，缺失即僵尸：惰性清理索引与三类快照（对齐 Go GetAllWorkers）
            if (!Redis::exists(RedisKeys::workerHeartbeat($workerId))) {
                Redis::hdel(RedisKeys::WORKERS, $workerId);
                foreach (['trends', 'process', 'slots'] as $type) {
                    Redis::del(RedisKeys::workerSnapshot($workerId, $type));
                }
                continue;
            }
            $info = json_decode($infoJson, true);
            if (!is_array($info)) {
                continue;
            }
            $result[] = [
                'id' => $workerId,
                'lang' => (string) ($info['lang'] ?? 'unknown'),
                'pid' => (int) ($info['pid'] ?? 0),
                'hostname' => (string) ($info['hostname'] ?? 'unknown'),
                'startedAt' => (string) ($info['startedAt'] ?? ''),
                // PHP/Rust/Python 写侧不写 lastHeartbeat，固定空串（UI 容忍）；Go 行会带值
                'lastHeartbeat' => (string) ($info['lastHeartbeat'] ?? ''),
                'isOnline' => true,
            ];
        }
        return $result;
    }

    // GET /monitor/worker/list —— 在线 worker 列表（对齐 Go GetWorkerList -> GetAllWorkers）
    public static function list(): array
    {
        return self::onlineWorkers();
    }

    // GET /monitor/worker/metrics —— 聚合所有在线 worker 指标 {workers,metrics,slots}（对齐 Go GetAllWorkerMetrics）
    // 每个在线 worker 读 :snapshot:process（指标）与 :snapshot:slots（并发槽，归一）；
    // PHP 读进程无"自身"内存快照，所有 worker 一律从 Redis 读其 process 快照（含写侧本节点）。
    public static function metrics(): array
    {
        $workerList = self::onlineWorkers();
        $metrics = [];
        $slots = [];
        $workers = [];

        foreach ($workerList as $worker) {
            $workerId = $worker['id'];

            $processRaw = Redis::get(RedisKeys::workerSnapshot($workerId, 'process'));
            $hasMetrics = false;
            if ($processRaw) {
                $snapshot = json_decode($processRaw, true);
                if (is_array($snapshot)) {
                    $metrics[$workerId] = $snapshot;
                    $hasMetrics = true;
                }
            }

            $slotsRaw = Redis::get(RedisKeys::workerSnapshot($workerId, 'slots'));
            $hasSlots = false;
            if ($slotsRaw) {
                $slotData = json_decode($slotsRaw, true);
                if (is_array($slotData)) {
                    $hasSlots = true;
                    // 兼容两种格式：直接存 {totalConcurrent,totalWaiting}；或 NestJS 版 {slots:[{c}],waiting:[{w}]}
                    if (array_key_exists('totalConcurrent', $slotData)) {
                        $slots[$workerId] = $slotData;
                    } else {
                        $totalConcurrent = 0;
                        foreach ($slotData['slots'] ?? [] as $slot) {
                            $totalConcurrent += (int) ($slot['c'] ?? 0);
                        }
                        $totalWaiting = 0;
                        foreach ($slotData['waiting'] ?? [] as $wait) {
                            $totalWaiting += (int) ($wait['w'] ?? 0);
                        }
                        $slots[$workerId] = ['totalConcurrent' => $totalConcurrent, 'totalWaiting' => $totalWaiting];
                    }
                }
            }
            // PHP 端无 slots 写侧，归一为零槽（对齐 Python，UI 不必判 absent）
            if (!$hasSlots) {
                $slots[$workerId] = ['totalConcurrent' => 0, 'totalWaiting' => 0];
            }

            $workers[] = [
                'id' => $workerId,
                'lang' => $worker['lang'],
                'pid' => $worker['pid'],
                'hostname' => $worker['hostname'],
                'startedAt' => $worker['startedAt'],
                'hasMetrics' => $hasMetrics,
                'hasSlots' => $hasSlots,
            ];
        }

        return ['workers' => $workers, 'metrics' => $metrics, 'slots' => $slots];
    }

    // GET /monitor/worker/trends?workerId= —— 趋势数据（对齐 Go GetWorkerTrends 语义）
    // 空 / 单 ID -> 返回单个 {eventLoop,memory,mysqlPool} 对象；"all" -> {workerId: trends} 映射。
    // 注：Go 的"空/自身 -> 本地内存环"分支在 PHP 不适用（读进程非已注册 worker，无本地环），
    // 一律从 Redis 读对应 id 的 :snapshot:trends，缺失/过期返回空壳。
    public static function trends(string $workerId): array
    {
        if ($workerId === 'all') {
            $result = [];
            foreach (self::onlineWorkers() as $worker) {
                $trends = self::readTrends($worker['id']);
                if ($trends !== null) {
                    $result[$worker['id']] = $trends;
                }
            }
            return $result;
        }

        // 空查询无可用"自身"id（读进程不是已注册 worker），返回空壳趋势对象
        if ($workerId === '') {
            return self::emptyTrends();
        }

        // 指定单个 worker：返回其趋势对象，无快照则空壳
        return self::readTrends($workerId) ?? self::emptyTrends();
    }

    // 读指定 worker 的 :snapshot:trends（JSON {eventLoop,memory,mysqlPool}），无/解析失败返回 null
    private static function readTrends(string $workerId): ?array
    {
        $raw = Redis::get(RedisKeys::workerSnapshot($workerId, 'trends'));
        if (!$raw) {
            return null;
        }
        $data = json_decode($raw, true);
        return is_array($data) ? $data : null;
    }

    // 空壳趋势（对齐写侧字段顺序 eventLoop/memory/mysqlPool）
    private static function emptyTrends(): array
    {
        return ['eventLoop' => [], 'memory' => [], 'mysqlPool' => []];
    }
}
