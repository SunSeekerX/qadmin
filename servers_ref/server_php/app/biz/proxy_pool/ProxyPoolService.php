<?php

namespace app\biz\proxy_pool;

use support\Redis;
use app\common\ApiException;
use app\common\DistributedLock;
use app\common\Logger;
use app\common\Lua;
use app\common\RedisKeys;
use app\modules\system\tenant\TenantContext;
use app\modules\system\i18n\BizErrors;

// 代理池服务（CRUD + 分组 + 传输层配置 + Redis 镜像/版本广播），对齐 NestJS proxy_pool.service.ts
//
// 跨后端协同（关键）：configs/groups/group:members 三个 Redis 结构由所有后端共享，
// 路由流量的后端(NestJS/Go)订阅 config-changed、据此重建选路表。本端为管理后台 CRUD 入口：
//   写 MySQL（权威） -> 写 Redis 镜像（HSET/SADD，不 DEL 共享 key）-> INCR route version -> PUBLISH config-changed
// MySQL 是唯一权威源；Redis configs 丢失后由任一后端启动 seed-if-absent 重建（本端 onWorkerStart 也参与）
//
// 运行态(per-context 熔断/权重/滑动窗口)由路由后端在内存维护并 write-through 到 qadmin:proxy:stats:*，
// 本端不产生运行态，route-stats/context-stats 直接聚合读 Redis 现有分片（无则返回空，标注 workerId=php-readonly）
class ProxyPoolService
{
    private const PROXY_COLS = [
        'tenant_id', 'create_time', 'update_time', 'create_by', 'update_by', 'remark', 'id', 'name', 'url', 'status',
        'is_healthy', 'last_health_check', 'health_check_failures', 'total_requests', 'success_requests',
        'avg_latency_ms', 'base_weight', 'tier', 'soft_concurrency_limit', 'hard_concurrency_limit',
        'last_capacity_probe', 'transport_config', 'expires_at', 'fallback_mode', 'backup_proxy_id', 'expiry_warn_days',
    ];

    // ========== 页面初始化 ==========

    // GET /proxy/init：代理(DESC) + 分组(sort) + 关联映射 + 健康检查配置 + 全局传输配置
    public static function getInitData(): array
    {
        $proxies = ProxyTenant::table('biz_proxy')->orderByDesc('id')->get(self::PROXY_COLS)->all();
        $groups = ProxyTenant::table('biz_proxy_group')->orderBy('sort', 'asc')->orderBy('id', 'asc')->get()->all();
        $rels = ProxyTenant::table('biz_proxy_group_rel')->get(['proxy_id', 'group_id'])->all();

        $proxyGroups = [];
        foreach ($rels as $rel) {
            $proxyGroups[(int) $rel->proxy_id][] = (int) $rel->group_id;
        }
        return [
            'proxies' => ['rows' => array_map([self::class, 'mapProxy'], $proxies), 'total' => count($proxies)],
            'groups' => ['rows' => array_map([self::class, 'mapGroup'], $groups)],
            'proxyGroups' => (object) $proxyGroups,
            'healthCheckConfig' => ProxyHealthService::getConfig(),
            'transportConfig' => (object) self::getTransportConfig(),
        ];
    }

    // ========== 代理 CRUD ==========

    // GET /proxy/list：name 模糊 + status/isHealthy 精确；无分页参数返回全量
    public static function findAll(array $query, int $skip, int $take): array
    {
        $q = ProxyTenant::table('biz_proxy');
        if (isset($query['name'])) {
            $q->where('name', 'like', '%' . $query['name'] . '%');
        }
        if (isset($query['status'])) {
            $q->where('status', $query['status']);
        }
        if (isset($query['isHealthy'])) {
            $q->where('is_healthy', $query['isHealthy']);
        }
        $total = (int) (clone $q)->count();
        $q->orderByDesc('id');
        if ($take > 0) {
            $q->offset(max(0, $skip))->limit($take);
        }
        $rows = $q->get(self::PROXY_COLS)->all();
        return ['rows' => array_map([self::class, 'mapProxy'], $rows), 'total' => $total];
    }

    public static function findById(int $id): ?array
    {
        return self::mapProxy(ProxyTenant::requireOwned('biz_proxy', $id));
    }

    // POST /proxy：写 MySQL -> 写 Redis 镜像 -> 广播
    public static function create(array $dto): array
    {
        ProxyTenant::validateReferences($dto);
        $now = gmdate('Y-m-d H:i:s');
        $insert = [
            'tenant_id' => ProxyTenant::id(),
            'name' => $dto['name'],
            'url' => $dto['url'],
            'create_time' => $now,
            'update_time' => $now,
            'create_by' => '',
            'update_by' => '',
            'remark' => $dto['remark'] ?? '',
        ];
        if (isset($dto['baseWeight'])) {
            $insert['base_weight'] = (int) $dto['baseWeight'];
        }
        if (isset($dto['tier'])) {
            $insert['tier'] = (int) $dto['tier'];
        }
        if (array_key_exists('transportConfig', $dto)) {
            $tc = ProxyPoolCore::sanitizeTransportConfig($dto['transportConfig']);
            $insert['transport_config'] = $tc ? json_encode($tc, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES) : null;
        }
        self::applyExpiryInsert($dto, $insert);

        $id = (int) ProxyTenant::table('biz_proxy')->insertGetId($insert);
        self::syncSingleProxyToRedis($id);
        self::publishConfigChanged();
        return ['id' => $id, 'message' => '创建成功'];
    }

    // POST /proxy/batch：URL 格式校验 + 批量 INSERT（分片 1000），返回 created/failed/errors
    public static function createMany(array $items): array
    {
        if (!$items) {
            return ['created' => 0, 'failed' => 0, 'createdIds' => [], 'errors' => []];
        }
        $valid = [];
        $errors = [];
        foreach ($items as $i => $item) {
            $url = isset($item['url']) ? trim((string) $item['url']) : '';
            if ($url === '') {
                $errors[] = ['index' => $i, 'url' => $item['url'] ?? null, 'reason' => 'URL 为空'];
            } elseif (!ProxyPoolCore::isValidProxyUrl($url)) {
                $errors[] = ['index' => $i, 'url' => $url, 'reason' => 'URL 格式错误，需要 protocol://host:port'];
            } else {
                $valid[] = ['name' => $item['name'] ?? $url, 'url' => $url];
            }
        }
        if (!$valid) {
            return ['created' => 0, 'failed' => count($errors), 'createdIds' => [], 'errors' => $errors];
        }

        $now = gmdate('Y-m-d H:i:s');
        $createdIds = [];
        foreach (array_chunk($valid, 1000) as $chunk) {
            // 逐条 insertGetId 以收集自增 ID（批量 insert 不回 ID）；同批包内顺序写入
            foreach ($chunk as $item) {
                $createdIds[] = (int) ProxyTenant::table('biz_proxy')->insertGetId([
                    'tenant_id' => ProxyTenant::id(),
                    'name' => $item['name'],
                    'url' => $item['url'],
                    'create_time' => $now,
                    'update_time' => $now,
                    'create_by' => '',
                    'update_by' => '',
                    'remark' => '',
                ]);
            }
        }
        // 增量写 Redis 镜像（不清已有），再广播一次
        foreach ($createdIds as $id) {
            self::writeProxyConfigToRedis($id);
        }
        self::publishConfigChanged();
        return ['created' => count($createdIds), 'failed' => count($errors), 'createdIds' => $createdIds, 'errors' => $errors];
    }

    // PUT /proxy/{id}
    public static function update(int $id, array $dto): array
    {
        ProxyTenant::requireOwned('biz_proxy', $id);
        ProxyTenant::validateReferences($dto);
        $update = ['update_time' => gmdate('Y-m-d H:i:s')];
        foreach (['name' => 'name', 'url' => 'url', 'remark' => 'remark'] as $dk => $col) {
            if (array_key_exists($dk, $dto)) {
                $update[$col] = $dto[$dk];
            }
        }
        if (array_key_exists('status', $dto)) {
            $update['status'] = (int) $dto['status'];
        }
        if (array_key_exists('baseWeight', $dto)) {
            $update['base_weight'] = (int) $dto['baseWeight'];
        }
        if (array_key_exists('tier', $dto)) {
            $update['tier'] = (int) $dto['tier'];
        }
        if (array_key_exists('transportConfig', $dto)) {
            $tc = ProxyPoolCore::sanitizeTransportConfig($dto['transportConfig']);
            $update['transport_config'] = $tc ? json_encode($tc, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES) : null;
        }
        self::applyExpiryUpdate($dto, $update);

        ProxyTenant::table('biz_proxy')->where('id', $id)->update($update);
        self::syncSingleProxyToRedis($id);
        self::publishConfigChanged();
        return ['message' => '更新成功'];
    }

    // DELETE /proxy/{id}：分组写锁内删 rel + 代理 + Redis 镜像
    public static function delete(int $id): array
    {
        self::withGroupWriteLock(function () use ($id) {
            ProxyTenant::requireOwned('biz_proxy', $id);
            ProxyTenant::table('biz_proxy_group_rel')->where('proxy_id', $id)->delete();
            ProxyTenant::table('biz_proxy')->where('id', $id)->delete();
            Redis::hDel(RedisKeys::PROXY_CONFIGS, (string) $id);
            // 从所有分组成员集合移除（孤儿清理由路由后端 reconcile 兜底，这里精确删已知关联）
            self::publishConfigChanged();
        });
        return ['message' => '删除成功'];
    }

    // DELETE /proxy/batch/{ids}
    public static function deleteMany(array $ids): array
    {
        if (!$ids) {
            return ['message' => '已删除 0 个代理'];
        }
        self::withGroupWriteLock(function () use ($ids) {
            ProxyTenant::requireIds('biz_proxy', $ids);
            ProxyTenant::table('biz_proxy_group_rel')->whereIn('proxy_id', $ids)->delete();
            ProxyTenant::table('biz_proxy')->whereIn('id', $ids)->delete();
            Redis::hDel(RedisKeys::PROXY_CONFIGS, ...array_map('strval', $ids));
            self::publishConfigChanged();
        });
        return ['message' => '已删除 ' . count($ids) . ' 个代理'];
    }

    // ========== 分组管理 ==========

    public static function findAllGroups(): array
    {
        $groups = ProxyTenant::table('biz_proxy_group')->orderBy('sort', 'asc')->orderBy('id', 'asc')->get()->all();
        return array_map([self::class, 'mapGroup'], $groups);
    }

    public static function createGroup(array $dto): array
    {
        ProxyTenant::validateReferences($dto);
        $now = gmdate('Y-m-d H:i:s');
        $insert = [
            'tenant_id' => ProxyTenant::id(),
            'name' => $dto['name'],
            'description' => $dto['description'] ?? null,
            'status' => isset($dto['status']) ? (int) $dto['status'] : 1,
            'sort' => isset($dto['sort']) ? (int) $dto['sort'] : 0,
            'create_time' => $now,
            'update_time' => $now,
            'create_by' => '',
            'update_by' => '',
            'remark' => '',
        ];
        if (array_key_exists('transportConfig', $dto)) {
            $tc = ProxyPoolCore::sanitizeTransportConfig($dto['transportConfig']);
            $insert['transport_config'] = $tc ? json_encode($tc, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES) : null;
        }
        $id = (int) ProxyTenant::table('biz_proxy_group')->insertGetId($insert);
        self::writeGroupToRedis($id);
        self::publishConfigChanged();
        return ['id' => $id, 'message' => '创建成功'];
    }

    public static function updateGroup(int $id, array $dto): array
    {
        ProxyTenant::requireOwned('biz_proxy_group', $id);
        ProxyTenant::validateReferences($dto);
        $update = ['update_time' => gmdate('Y-m-d H:i:s')];
        if (array_key_exists('name', $dto)) {
            $update['name'] = $dto['name'];
        }
        if (array_key_exists('description', $dto)) {
            $update['description'] = $dto['description'];
        }
        if (array_key_exists('status', $dto)) {
            $update['status'] = (int) $dto['status'];
        }
        if (array_key_exists('sort', $dto)) {
            $update['sort'] = (int) $dto['sort'];
        }
        if (array_key_exists('transportConfig', $dto)) {
            $tc = ProxyPoolCore::sanitizeTransportConfig($dto['transportConfig']);
            $update['transport_config'] = $tc ? json_encode($tc, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES) : null;
        }
        ProxyTenant::table('biz_proxy_group')->where('id', $id)->update($update);
        self::writeGroupToRedis($id);
        self::publishConfigChanged();
        return ['message' => '更新成功'];
    }

    // DELETE /proxy/group/{id}：分组写锁内删 rel + group + 受影响代理的 groupIds 镜像
    public static function deleteGroup(int $id): array
    {
        self::withGroupWriteLock(function () use ($id) {
            ProxyTenant::requireOwned('biz_proxy_group', $id);
            $affected = ProxyTenant::table('biz_proxy_group_rel')->where('group_id', $id)->pluck('proxy_id')->all();
            ProxyTenant::table('biz_proxy_group_rel')->where('group_id', $id)->delete();
            ProxyTenant::table('biz_proxy_group')->where('id', $id)->delete();
            Redis::hDel(RedisKeys::PROXY_GROUPS, (string) $id);
            Redis::del(RedisKeys::proxyGroupMembers($id));
            // 受影响代理重写镜像（groupIds 已变）
            foreach ($affected as $proxyId) {
                self::writeProxyConfigToRedis((int) $proxyId);
            }
            self::publishConfigChanged();
        });
        return ['message' => '删除成功'];
    }

    // GET /proxy/{id}/groups
    public static function getProxyGroupIds(int $proxyId): array
    {
        ProxyTenant::requireOwned('biz_proxy', $proxyId);
        return array_map('intval', ProxyTenant::table('biz_proxy_group_rel')->where('proxy_id', $proxyId)->pluck('group_id')->all());
    }

    // POST /proxy/groups/batch
    public static function getProxiesGroupIds(array $proxyIds): array
    {
        if (!$proxyIds) {
            return [];
        }
        ProxyTenant::requireIds('biz_proxy', $proxyIds);
        $rels = ProxyTenant::table('biz_proxy_group_rel')->whereIn('proxy_id', $proxyIds)->get(['proxy_id', 'group_id'])->all();
        $map = [];
        foreach ($rels as $rel) {
            $map[(int) $rel->proxy_id][] = (int) $rel->group_id;
        }
        return $map;
    }

    // PUT /proxy/{id}/groups：分组写锁内 校验代理/分组存在 -> delete+insert rel -> 改成员集合 + 代理镜像
    public static function setProxyGroups(int $proxyId, array $groupIds): array
    {
        self::withGroupWriteLock(function () use ($proxyId, $groupIds) {
            ProxyTenant::requireOwned('biz_proxy', $proxyId);
            $uniqueIds = array_values(array_unique($groupIds));
            if ($uniqueIds) {
                $existing = array_map('intval', ProxyTenant::table('biz_proxy_group')->whereIn('id', $uniqueIds)->pluck('id')->all());
                $invalid = array_diff($uniqueIds, $existing);
                if ($invalid) {
                    throw BizErrors::bizError('NOT_FOUND');
                }
            }
            $oldGroupIds = array_map('intval', ProxyTenant::table('biz_proxy_group_rel')->where('proxy_id', $proxyId)->pluck('group_id')->all());

            ProxyTenant::table('biz_proxy_group_rel')->where('proxy_id', $proxyId)->delete();
            if ($uniqueIds) {
                $now = gmdate('Y-m-d H:i:s');
                $rows = array_map(fn ($gid) => [
                    'tenant_id' => ProxyTenant::id(),
                    'proxy_id' => $proxyId,
                    'group_id' => $gid,
                    'create_time' => $now,
                    'update_time' => $now,
                    'create_by' => '',
                    'update_by' => '',
                    'remark' => '',
                ], $uniqueIds);
                ProxyTenant::table('biz_proxy_group_rel')->insert($rows);
            }

            // Redis 成员集合差量 + 代理镜像
            foreach (array_diff($oldGroupIds, $uniqueIds) as $gid) {
                Redis::sRem(RedisKeys::proxyGroupMembers($gid), (string) $proxyId);
            }
            foreach (array_diff($uniqueIds, $oldGroupIds) as $gid) {
                Redis::sAdd(RedisKeys::proxyGroupMembers($gid), (string) $proxyId);
            }
            self::writeProxyConfigToRedis($proxyId);
            self::publishConfigChanged();
        });
        return ['message' => '设置成功'];
    }

    // ========== 全局传输层配置 ==========

    public static function getTransportConfig(): array
    {
        $row = ProxyTenant::table('biz_proxy_config')->where('config_key', 'transport')->first(['config_json']);
        return $row ? (ProxyPoolCore::decodeJson($row->config_json) ?? []) : [];
    }

    public static function updateTransportConfig(array $partial): array
    {
        ProxyTenant::validateReferences(['transportConfig' => $partial]);
        $merged = [];
        foreach (array_merge(self::getTransportConfig(), $partial) as $k => $v) {
            if ($v !== null) {
                $merged[$k] = $v;
            }
        }
        $now = gmdate('Y-m-d H:i:s');
        $json = json_encode($merged, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
        $row = ProxyTenant::table('biz_proxy_config')->where('config_key', 'transport')->first(['id']);
        if ($row) {
            ProxyTenant::table('biz_proxy_config')->where('id', $row->id)->update(['config_json' => $json, 'update_time' => $now]);
        } else {
            ProxyTenant::table('biz_proxy_config')->insert([
                'tenant_id' => ProxyTenant::id(),
                'config_key' => 'transport',
                'config_value' => '',
                'description' => '传输层配置',
                'config_json' => $json,
                'create_time' => $now,
                'update_time' => $now,
                'create_by' => '',
                'update_by' => '',
                'remark' => '',
            ]);
        }
        self::publishConfigChanged();
        return $merged;
    }

    // ========== 路由表 / 运行态调试（只读聚合 Redis 现有分片）==========

    // GET /proxy/route-stats：本端不维护路由表，读 Redis stats key 汇总 context（标注 readonly 后端）
    public static function getRouteStats(): array
    {
        $contextKeys = [];
        $statesSize = 0;
        $proxyIds = ProxyTenant::table('biz_proxy')->pluck('id')->all();
        $keys = self::statsKeys($proxyIds);
        $active = Redis::pipeline(function ($pipe) use ($keys) {
            foreach ($keys as $key) { $pipe->exists($key); }
        });
        foreach ($keys as $index => $key) {
            if (empty($active[$index])) { continue; }
            $suffix = substr($key, strlen(RedisKeys::PROXY_STATS_PREFIX));
            if (str_ends_with($suffix, RedisKeys::PROXY_STATS_PROBE_SUFFIX)) {
                continue;
            }
            $statesSize++;
            $colon = strpos($suffix, ':');
            if ($colon !== false) {
                $contextKeys[substr($suffix, $colon + 1)] = true;
            }
        }
        return [
            'workerId' => 'php-readonly',
            'version' => (int) (Redis::get(RedisKeys::PROXY_ROUTE_VERSION) ?: 0),
            'routeTableSize' => 0,
            'fallbackTableSize' => 0,
            'proxyStatesSize' => $statesSize,
            'contextKeys' => array_keys($contextKeys),
        ];
    }

    // GET /proxy/{id}/context-stats：聚合该代理所有 context 的 Redis 分片运行态（多分片取最近活跃）
    public static function getProxyContextStats(int $proxyId): array
    {
        ProxyTenant::requireOwned('biz_proxy', $proxyId);
        $stats = [];
        $prefix = RedisKeys::PROXY_STATS_PREFIX;
        $keys = self::statsKeys([$proxyId]);
        $shards = Redis::pipeline(function ($pipe) use ($keys) {
            foreach ($keys as $key) { $pipe->hGetAll($key); }
        });
        foreach ($keys as $index => $key) {
            $suffix = substr($key, strlen($prefix));
            if (str_ends_with($suffix, RedisKeys::PROXY_STATS_PROBE_SUFFIX)) {
                continue;
            }
            $colon = strpos($suffix, ':');
            if ($colon === false || (int) substr($suffix, 0, $colon) !== $proxyId) {
                continue;
            }
            $contextKey = substr($suffix, $colon + 1);
            $shardMap = $shards[$index];
            if (!$shardMap) {
                continue;
            }
            // 取最近活跃分片的窗口快照（5m window 的聚合，对齐 NestJS getProxyContextStats）
            $newest = null;
            foreach ($shardMap as $json) {
                $s = json_decode($json, true);
                if (!is_array($s)) {
                    continue;
                }
                if ($newest === null || ($s['la'] ?? 0) > ($newest['la'] ?? 0)) {
                    $newest = $s;
                }
            }
            if ($newest === null) {
                continue;
            }
            $w5 = self::aggregateWindow($newest['w5'] ?? null);
            $stats[] = [
                'contextKey' => $contextKey,
                'weight' => (int) ($newest['wt'] ?? 0),
                'successRate' => $w5['successRate'],
                'avgLatencyMs' => $w5['avgLatency'],
                'circuitState' => $newest['cb']['state'] ?? 'closed',
                'requests' => $w5['requests'],
            ];
        }
        return ['workerId' => 'php-readonly', 'stats' => $stats];
    }

    // ========== Redis 镜像写入 ==========

    // 启动时 seed-if-absent：Redis configs 为空则抢锁从 MySQL 全量种子（与 NestJS/Go 共享锁，幂等）
    public static function ensureRedisStateSeeded(): void
    {
        if (Redis::exists(RedisKeys::PROXY_CONFIGS)) {
            return;
        }
        $result = DistributedLock::withLock(RedisKeys::PROXY_LOCK_SEED, function () {
            if (Redis::exists(RedisKeys::PROXY_CONFIGS)) {
                return;
            }
            TenantContext::runIgnore(fn () => self::seedAllToRedis());
        }, RedisKeys::TTL_PROXY_SYNC_LOCK_MS);
        if ($result === null) {
            Logger::info('proxy', '未获取到 seed 锁，其他后端正在种子');
        }
    }

    // 全量种子（HSETNX 逐条，不 DEL 共享 key），对齐 seedConfigsToRedis
    private static function seedAllToRedis(): void
    {
        $proxies = ProxyTenant::table('biz_proxy')->get(self::PROXY_COLS)->all();
        $rels = ProxyTenant::table('biz_proxy_group_rel')->get(['proxy_id', 'group_id'])->all();
        $groups = ProxyTenant::table('biz_proxy_group')->get()->all();

        $proxyGroupMap = [];
        $groupMembers = [];
        foreach ($rels as $rel) {
            $proxyGroupMap[(int) $rel->proxy_id][] = (int) $rel->group_id;
            $groupMembers[(int) $rel->group_id][] = (int) $rel->proxy_id;
        }
        foreach ($proxies as $p) {
            $config = ProxyPoolCore::buildStaticConfig($p, $proxyGroupMap[(int) $p->id] ?? []);
            Redis::hSetNx(RedisKeys::PROXY_CONFIGS, (string) $p->id, json_encode($config, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES));
        }
        foreach ($groups as $g) {
            $cache = ProxyPoolCore::buildGroupCache($g);
            Redis::hSetNx(RedisKeys::PROXY_GROUPS, (string) $g->id, json_encode($cache, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES));
        }
        foreach ($groupMembers as $gid => $members) {
            if ($members) {
                Redis::sAdd(RedisKeys::proxyGroupMembers($gid), ...array_map('strval', $members));
            }
        }
        Redis::setNx(RedisKeys::PROXY_ROUTE_VERSION, '1');
        Logger::info('proxy', '配置已 seed 到 Redis');
    }

    // 写单个代理镜像（含 groupIds），对齐 syncSingleProxyToRedis
    private static function syncSingleProxyToRedis(int $id): void
    {
        self::writeProxyConfigToRedis($id);
    }

    private static function writeProxyConfigToRedis(int $id): void
    {
        $row = ProxyTenant::table('biz_proxy')->where('id', $id)->first(self::PROXY_COLS);
        if (!$row) {
            Redis::hDel(RedisKeys::PROXY_CONFIGS, (string) $id);
            return;
        }
        $groupIds = self::getProxyGroupIds($id);
        $config = ProxyPoolCore::buildStaticConfig($row, $groupIds);
        Redis::hSet(RedisKeys::PROXY_CONFIGS, (string) $id, json_encode($config, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES));
    }

    private static function writeGroupToRedis(int $id): void
    {
        $row = ProxyTenant::table('biz_proxy_group')->where('id', $id)->first();
        if (!$row) {
            Redis::hDel(RedisKeys::PROXY_GROUPS, (string) $id);
            return;
        }
        $cache = ProxyPoolCore::buildGroupCache($row);
        Redis::hSet(RedisKeys::PROXY_GROUPS, (string) $id, json_encode($cache, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES));
    }

    // INCR route version + PUBLISH config-changed（路由后端据此重建路由表），对齐 publishConfigChanged
    public static function publishConfigChanged(): void
    {
        $version = Redis::incr(RedisKeys::PROXY_ROUTE_VERSION);
        Redis::publish(RedisKeys::PROXY_CONFIG_CHANGED_CHANNEL, (string) $version);
    }

    // 分组写锁（deleteGroup/setProxyGroups/delete 共享），对齐 withGroupWriteLock
    private static function withGroupWriteLock(callable $fn)
    {
        $token = DistributedLock::tryAcquire(RedisKeys::PROXY_LOCK_GROUP_WRITE, RedisKeys::TTL_PROXY_GROUP_WRITE_LOCK_MS);
        if ($token === null) {
            throw new ApiException('分组操作正在进行中，请稍后重试', 500);
        }
        try {
            return $fn();
        } finally {
            DistributedLock::release(RedisKeys::PROXY_LOCK_GROUP_WRITE, $token);
        }
    }

    // ========== 工具 ==========

    // 仅读取所属代理的运行态索引；避免租户请求遍历全站 Redis。
    private static function statsKeys(array $proxyIds): array
    {
        $keys = [];
        foreach (array_chunk($proxyIds, 500) as $ids) {
            $members = Redis::pipeline(function ($pipe) use ($ids) {
                foreach ($ids as $proxyId) { $pipe->zRange(RedisKeys::proxyStatsKeys((int) $proxyId), 0, -1); }
            });
            foreach ($ids as $index => $proxyId) {
                $prefix = RedisKeys::PROXY_STATS_PREFIX . $proxyId . ':';
                foreach ($members[$index] as $key) {
                    if (str_starts_with($key, $prefix) && !str_ends_with($key, RedisKeys::PROXY_STATS_PROBE_SUFFIX)) {
                        $keys[] = $key;
                    }
                }
            }
        }
        return $keys;
    }

    // 聚合滑动窗口序列化结构（NestJS SlidingWindow.serialize：{b:[{r,s,tl,ml,ts}],bd}）
    private static function aggregateWindow(?array $w): array
    {
        if (!$w || empty($w['b'])) {
            return ['requests' => 0, 'successes' => 0, 'avgLatency' => 0, 'successRate' => 1.0];
        }
        $requests = 0;
        $successes = 0;
        $totalLatency = 0;
        foreach ($w['b'] as $bucket) {
            $requests += $bucket['r'] ?? 0;
            $successes += $bucket['s'] ?? 0;
            $totalLatency += $bucket['tl'] ?? 0;
        }
        return [
            'requests' => $requests,
            'successes' => $successes,
            'avgLatency' => $requests > 0 ? (int) round($totalLatency / $requests) : 0,
            'successRate' => $requests > 0 ? $successes / $requests : 1.0,
        ];
    }

    private static function applyExpiryInsert(array $dto, array &$insert): void
    {
        if (array_key_exists('expiresAt', $dto)) {
            $insert['expires_at'] = self::bizTimeToUtc($dto['expiresAt']);
        }
        if (array_key_exists('fallbackMode', $dto)) {
            $insert['fallback_mode'] = $dto['fallbackMode'];
        }
        if (array_key_exists('backupProxyId', $dto)) {
            $insert['backup_proxy_id'] = $dto['backupProxyId'];
        }
        if (array_key_exists('expiryWarnDays', $dto)) {
            $insert['expiry_warn_days'] = (int) $dto['expiryWarnDays'];
        }
    }

    private static function applyExpiryUpdate(array $dto, array &$update): void
    {
        if (array_key_exists('expiresAt', $dto)) {
            $update['expires_at'] = self::bizTimeToUtc($dto['expiresAt']);
        }
        if (array_key_exists('fallbackMode', $dto)) {
            $update['fallback_mode'] = $dto['fallbackMode'];
        }
        if (array_key_exists('backupProxyId', $dto)) {
            $update['backup_proxy_id'] = $dto['backupProxyId'];
        }
        if (array_key_exists('expiryWarnDays', $dto)) {
            $update['expiry_warn_days'] = (int) $dto['expiryWarnDays'];
        }
    }

    // 业务时区时间字符串 -> UTC datetime（空串=null 清除）；对齐 NestJS parseBizTime + DB 存 UTC
    private static function bizTimeToUtc(?string $s): ?string
    {
        if ($s === null || $s === '') {
            return null;
        }
        $tz = new \DateTimeZone(\app\common\Env::bizTimezone());
        $dt = new \DateTime($s, $tz);
        $dt->setTimezone(new \DateTimeZone('UTC'));
        return $dt->format('Y-m-d H:i:s');
    }

    // 代理行 -> camelCase 响应（对齐 NestJS 实体序列化字段名）
    private static function mapProxy(object $row): array
    {
        return [
            'createTime' => ProxyPoolCore::toIso($row->create_time),
            'updateTime' => ProxyPoolCore::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
            'id' => (int) $row->id,
            'tenantId' => (int) $row->tenant_id,
            'name' => $row->name,
            'url' => $row->url,
            'status' => (int) $row->status,
            'isHealthy' => (int) $row->is_healthy,
            'lastHealthCheck' => ProxyPoolCore::toIso($row->last_health_check),
            'healthCheckFailures' => (int) $row->health_check_failures,
            'totalRequests' => (int) $row->total_requests,
            'successRequests' => (int) $row->success_requests,
            'avgLatencyMs' => (int) $row->avg_latency_ms,
            'baseWeight' => (int) $row->base_weight,
            'tier' => (int) $row->tier,
            'softConcurrencyLimit' => (int) $row->soft_concurrency_limit,
            'hardConcurrencyLimit' => (int) $row->hard_concurrency_limit,
            'lastCapacityProbe' => ProxyPoolCore::toIso($row->last_capacity_probe),
            'transportConfig' => ProxyPoolCore::decodeJson($row->transport_config),
            'expiresAt' => ProxyPoolCore::toIso($row->expires_at),
            'fallbackMode' => $row->fallback_mode,
            'backupProxyId' => $row->backup_proxy_id !== null ? (int) $row->backup_proxy_id : null,
            'expiryWarnDays' => (int) $row->expiry_warn_days,
        ];
    }

    private static function mapGroup(object $row): array
    {
        return [
            'createTime' => ProxyPoolCore::toIso($row->create_time),
            'updateTime' => ProxyPoolCore::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
            'id' => (int) $row->id,
            'tenantId' => (int) $row->tenant_id,
            'name' => $row->name,
            'description' => $row->description,
            'status' => (int) $row->status,
            'sort' => (int) $row->sort,
            'transportConfig' => ProxyPoolCore::decodeJson($row->transport_config),
        ];
    }
}
