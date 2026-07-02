<?php

namespace app\modules\system\config;

use support\Db;
use support\Redis;
use app\common\Env;
use app\common\RedisKeys;
use app\common\ApiException;

// 参数设置服务（对齐 NestJS SysConfigService）。无前缀表 config，无 ORM 关系
// 缓存逐字对齐 NestJS 物理 key qadmin:sys:config:{key}，与 NestJS 共享运行态
class ConfigService
{
    // 列表响应列
    private const SELECT_COLS = ['config_id', 'config_name', 'config_key', 'config_value', 'config_type',
        'create_time', 'update_time', 'create_by', 'update_by', 'remark'];

    // 新增或更改（add/update 共用），键名重复则抛错；update 传 configId 排除自身
    public static function addOrUpdate(array $dto): void
    {
        $configId = $dto['configId'] ?? null;
        if (self::findByConfigKey($dto['configKey'], $configId)) {
            throw new ApiException('参数键值已存在，请更换');
        }
        $now = gmdate('Y-m-d H:i:s');
        if ($configId) {
            $existing = self::findById((int) $configId);
            Db::table('sys_config')->where('config_id', (int) $configId)->update([
                'config_name' => $dto['configName'] ?? '',
                'config_key' => $dto['configKey'] ?? '',
                'config_value' => $dto['configValue'] ?? '',
                'config_type' => $dto['configType'] ?? 'N',
                'remark' => $dto['remark'] ?? '',
                'update_by' => $dto['updateBy'] ?? '',
                'update_time' => $now,
            ]);
            // 改键时旧 key 缓存一并失效（对齐 NestJS）
            if ($existing && $existing['configKey'] !== ($dto['configKey'] ?? '')) {
                Redis::del(RedisKeys::sysConfig($existing['configKey']));
            }
            Redis::del(RedisKeys::sysConfig($dto['configKey'] ?? ''));
            self::broadcastConfigChange();
            return;
        }
        Db::table('sys_config')->insert([
            'config_name' => $dto['configName'] ?? '',
            'config_key' => $dto['configKey'] ?? '',
            'config_value' => $dto['configValue'] ?? '',
            'config_type' => $dto['configType'] ?? 'N',
            'remark' => $dto['remark'] ?? '',
            'create_by' => $dto['createBy'] ?? '',
            'update_by' => $dto['updateBy'] ?? '',
            'create_time' => $now,
            'update_time' => $now,
        ]);
        Redis::del(RedisKeys::sysConfig($dto['configKey'] ?? ''));
        self::broadcastConfigChange();
    }

    // 配置变更广播（跨后端契约）：INCR 版本号 + PUBLISH，通知持 L1 内存缓存的他端（如 NestJS）失效
    private static function broadcastConfigChange(): void
    {
        $version = Redis::incr(RedisKeys::CONFIG_VERSION);
        Redis::publish(RedisKeys::CONFIG_REFRESH, (string) $version);
    }

    // 分页查询：configName/configKey 模糊、configType 精确、params 时间范围（含 end+1天）
    public static function list(array $dto, int $offset, int $limit): array
    {
        $q = Db::table('sys_config');
        if (!empty($dto['configName'])) {
            $q->where('config_name', 'like', '%' . $dto['configName'] . '%');
        }
        if (!empty($dto['configKey'])) {
            $q->where('config_key', 'like', '%' . $dto['configKey'] . '%');
        }
        if (!empty($dto['configType'])) {
            $q->where('config_type', $dto['configType']);
        }
        if (!empty($dto['params']) && is_array($dto['params'])) {
            // 业务时区日期范围 → UTC（对齐 NestJS bizDateRangeWhere）
            [$lo, $hi] = Env::bizDateRange($dto['params']['beginTime'] ?? null, $dto['params']['endTime'] ?? null);
            if ($lo) $q->where('create_time', '>=', $lo);
            if ($hi) $q->where('create_time', '<=', $hi);
        }
        $total = (clone $q)->count();
        // take=0（前端未传 pageSize）时与 NestJS 一致返回 0 行
        $rows = $limit > 0 ? $q->offset($offset)->limit($limit)->get(self::SELECT_COLS) : collect([]);
        return ['rows' => array_map([self::class, 'toJson'], $rows->all()), 'total' => $total];
    }

    // 通过 id 查询，未找到返回 null（对齐 NestJS findOneBy）
    public static function findById(int $configId): ?array
    {
        $row = Db::table('sys_config')->where('config_id', $configId)->first(self::SELECT_COLS);
        return $row ? self::toJson($row) : null;
    }

    // 通过 id 数组删除：DELETE WHERE config_id IN (...)，删不存在的为无操作
    public static function delete(array $configIds): void
    {
        $ids = array_map('intval', $configIds);
        if (!$ids) {
            return;
        }
        // 删前取出 configKey 以失效对应缓存（对齐 NestJS）
        $rows = Db::table('sys_config')->whereIn('config_id', $ids)->get(['config_key']);
        Db::table('sys_config')->whereIn('config_id', $ids)->delete();
        $keys = array_map(fn($row) => RedisKeys::sysConfig((string) $row->config_key), $rows->all());
        if ($keys) {
            Redis::del(...$keys);
        }
        self::broadcastConfigChange();
    }

    // 按 configKey 查重，configId 存在则排除自身
    public static function findByConfigKey(string $configKey, $configId = null): ?object
    {
        $q = Db::table('sys_config')->where('config_key', $configKey);
        if ($configId) {
            $q->where('config_id', '!=', (int) $configId);
        }
        return $q->first();
    }

    // 懒查询参数值并写入 Redis 缓存（read-then-rebuild，负缓存 ''，写入不设 TTL）
    public static function lazyFindByConfigKey(string $configKey): string
    {
        $cached = Redis::get(RedisKeys::sysConfig($configKey));
        if ($cached) {
            return $cached;
        }
        $row = Db::table('sys_config')->where('config_key', $configKey)->first(['config_value']);
        $value = $row ? (string) $row->config_value : '';
        // 配置缓存写 TTL（对齐 NestJS sys:config TTL 86400），避免无 TTL 永不过期残留旧值
        Redis::setex(RedisKeys::sysConfig($configKey), RedisKeys::TTL_CONFIG_CACHE, $value);
        return $value;
    }

    // 清除缓存：SCAN match qadmin:sys:config:* 后 DEL（禁用 KEYS）。对齐 NestJS refreshCache 只 SCAN+DEL 不广播
    public static function refreshCache(): void
    {
        $cursor = '0';
        $keys = [];
        do {
            [$cursor, $batch] = Redis::scan($cursor, ['MATCH' => 'qadmin:sys:config:*', 'COUNT' => 100]);
            if ($batch) {
                $keys = array_merge($keys, $batch);
            }
        } while ((string) $cursor !== '0');
        if ($keys) {
            Redis::del(...$keys);
        }
    }

    // DB 行 -> JSON：列名转 camelCase，datetime(6) 转 ISO-8601 UTC（Z），对齐 Express res.json
    private static function toJson(object $row): array
    {
        return [
            'configId' => $row->config_id,
            'configName' => $row->config_name,
            'configKey' => $row->config_key,
            'configValue' => $row->config_value,
            'configType' => $row->config_type,
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
        ];
    }

    // MySQL datetime(6)（UTC）-> ISO-8601 UTC：2022-01-06T05:39:57.695Z
    private static function toIso(?string $dt): ?string
    {
        if (!$dt) {
            return null;
        }
        $t = strtotime($dt . ' UTC');
        $ms = 0;
        if (str_contains($dt, '.')) {
            $frac = substr(strrchr($dt, '.'), 1);
            $ms = (int) substr(str_pad($frac, 3, '0'), 0, 3);
        }
        return gmdate('Y-m-d\TH:i:s', $t) . sprintf('.%03dZ', $ms);
    }
}
