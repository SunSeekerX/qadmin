<?php

namespace app\modules\infra\file;

use support\Db;
use app\common\Crypto;
use app\common\ApiException;
use app\modules\infra\file\storage\StorageFactory;

// 文件服务：静态方法 + query builder，关联在代码里拼，无 ORM 关系。逐行对齐 NestJS FileService
// 表名：file_config（存储配置）、file（文件记录，注意表名就是 file 不是 file_record）
class FileService
{
    private const SUPPORTED_MASTER_STORAGES = ['local', 's3', 'ftp', 'sftp'];

    // L1 缓存主配置（进程内），配置变更时清空。常驻 worker 下与 NestJS 单实例行为一致
    // 注意：多 worker/多端共存时仅清自己进程的缓存 -> 其他 worker 保持旧主配置直到重启（与 NestJS 同有此问题，见 gotchas）
    private static ?object $masterCache = null;

    // 取主配置：L1 -> DB（master='1' LIMIT 1）；无主配置抛错
    public static function getMasterConfig(): object
    {
        if (self::$masterCache === null) {
            self::$masterCache = Db::table('file_config')->where('master', '1')->first() ?: null;
        }
        if (self::$masterCache === null) {
            throw new ApiException('未配置主文件存储，请先在文件配置中设置主配置');
        }
        return self::$masterCache;
    }

    // 上传：走主配置，按 日期/UUID.ext 生成 key，落存储 + 记录，返回新记录 id
    public static function upload(?array $file): array
    {
        if (!$file) {
            throw new ApiException('未接收到上传文件');
        }
        $config = self::getMasterConfig();
        $storage = StorageFactory::create($config->storage, self::decodeConfig($config->config));
        $ext = self::extname($file['name']);
        $storagePath = gmdate('Y/m/d') . '/' . Crypto::uuid() . $ext;
        $url = $storage->upload($storagePath, $file['content'], $file['mime']);
        $now = gmdate('Y-m-d H:i:s');
        $id = (int) Db::table('file')->insertGetId([
            'config_id' => (int) $config->id,
            'name' => $file['name'],
            'path' => $storagePath,
            'url' => $url,
            'type' => $file['mime'],
            'size' => (int) $file['size'],
            'create_by' => '',
            'update_by' => '',
            'create_time' => $now,
            'update_time' => $now,
        ]);
        return ['id' => $id, 'name' => $file['name'], 'url' => $url, 'size' => (int) $file['size']];
    }

    // 下载内容：按 id 取记录 -> 取其存储配置 -> 从存储后端按 path 读字节
    public static function getContent(int $id): array
    {
        $record = Db::table('file')->where('id', $id)->first();
        if (!$record) {
            throw new ApiException('文件不存在');
        }
        $config = Db::table('file_config')->where('id', (int) $record->config_id)->first();
        if (!$config) {
            throw new ApiException('文件存储配置不存在');
        }
        $storage = StorageFactory::create($config->storage, self::decodeConfig($config->config));
        $content = $storage->getContent($record->path);
        return ['record' => $record, 'content' => $content];
    }

    // 文件分页：name LIKE（仅 truthy）；order id DESC；take=0 复刻 TypeORM LIMIT 0（空 rows，total 真实）
    public static function fileList(?string $name, int $skip, int $take): array
    {
        $build = function () use ($name) {
            $q = Db::table('file');
            if ($name !== null && $name !== '') {
                $q->where('name', 'like', '%' . $name . '%');
            }
            return $q;
        };
        $total = (int) $build()->count();
        if ($take <= 0) {
            return ['rows' => [], 'total' => $total];
        }
        $rows = $build()->orderBy('id', 'desc')->offset($skip)->limit($take)->get()->all();
        return ['rows' => array_map([self::class, 'mapFileRow'], $rows), 'total' => $total];
    }

    // 删除文件：先按记录各自的配置删存储（best-effort），再一条 WHERE id IN(...) 删记录
    public static function deleteFile(array $idArr): void
    {
        $ids = self::normalizeIds($idArr);
        if (!$ids) {
            return;
        }
        $records = Db::table('file')->whereIn('id', $ids)->get()->all();
        $configIds = array_values(array_unique(array_map(fn ($r) => (int) $r->config_id, $records)));
        $configMap = [];
        if ($configIds) {
            foreach (Db::table('file_config')->whereIn('id', $configIds)->get()->all() as $config) {
                $configMap[(int) $config->id] = $config;
            }
        }
        foreach ($records as $record) {
            $config = $configMap[(int) $record->config_id] ?? null;
            if ($config) {
                StorageFactory::create($config->storage, self::decodeConfig($config->config))->delete($record->path);
            }
        }
        Db::table('file')->whereIn('id', $ids)->delete();
    }

    // ========== 存储配置 ==========

    // 新增配置：master 缺省 '0'，config 存 JSON 字符串，create/update_time = UTC now；末尾清 L1
    public static function addConfig(array $dto): void
    {
        if (($dto['master'] ?? '0') === '1' && !in_array($dto['storage'], self::SUPPORTED_MASTER_STORAGES, true)) {
            throw new ApiException('当前不支持该存储类型作为主配置: ' . $dto['storage']);
        }
        $now = gmdate('Y-m-d H:i:s');
        Db::table('file_config')->insert([
            'name' => $dto['name'],
            'storage' => $dto['storage'],
            'config' => json_encode($dto['config'], JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES),
            'master' => $dto['master'] ?? '0',
            'create_by' => '',
            'update_by' => '',
            'remark' => '',
            'create_time' => $now,
            'update_time' => $now,
        ]);
        self::$masterCache = null;
    }

    // 编辑配置：存在性校验后更新 name/storage/config/master/update_time（master 可在此升降级）；末尾清 L1
    public static function updateConfig(array $dto): void
    {
        $exist = Db::table('file_config')->where('id', (int) $dto['id'])->first();
        if (!$exist) {
            throw new ApiException('存储配置不存在');
        }
        if (($dto['master'] ?? '0') === '1' && !in_array($dto['storage'], self::SUPPORTED_MASTER_STORAGES, true)) {
            throw new ApiException('当前不支持该存储类型作为主配置: ' . $dto['storage']);
        }
        // 密钥子键留空/打码值则保持原值，避免把出参打码的 ****** 写回覆盖真实凭据（对齐 NestJS mergeConfigSecrets）
        $config = self::mergeConfigSecrets($dto['config'], self::decodeConfig($exist->config));
        Db::table('file_config')->where('id', (int) $dto['id'])->update([
            'name' => $dto['name'],
            'storage' => $dto['storage'],
            'config' => json_encode($config, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES),
            'master' => $dto['master'] ?? '0',
            'update_time' => gmdate('Y-m-d H:i:s'),
        ]);
        self::$masterCache = null;
    }

    // 设为主配置：先把所有 master='1' 降级，再把目标升为 master='1'（两条独立 UPDATE，非事务，对齐 NestJS）；末尾清 L1
    public static function setMaster(int $id): void
    {
        $exist = Db::table('file_config')->where('id', $id)->first();
        if (!$exist) {
            throw new ApiException('存储配置不存在');
        }
        if (!in_array($exist->storage, self::SUPPORTED_MASTER_STORAGES, true)) {
            throw new ApiException('当前不支持该存储类型作为主配置: ' . $exist->storage);
        }
        $now = gmdate('Y-m-d H:i:s');
        Db::table('file_config')->where('master', '1')->update(['master' => '0', 'update_time' => $now]);
        Db::table('file_config')->where('id', $id)->update(['master' => '1', 'update_time' => $now]);
        self::$masterCache = null;
    }

    // 删除配置：一条 WHERE id IN(...)，无存在性校验、无级联（orphans file 记录，对齐 NestJS）；末尾清 L1
    public static function deleteConfig(array $idArr): void
    {
        $ids = self::normalizeIds($idArr);
        if ($ids) {
            Db::table('file_config')->whereIn('id', $ids)->delete();
        }
        self::$masterCache = null;
    }

    // 配置分页：name LIKE（仅 truthy）；order create_time ASC；take=0 复刻 LIMIT 0
    public static function configList(?string $name, int $skip, int $take): array
    {
        $build = function () use ($name) {
            $q = Db::table('file_config');
            if ($name !== null && $name !== '') {
                $q->where('name', 'like', '%' . $name . '%');
            }
            return $q;
        };
        $total = (int) $build()->count();
        if ($take <= 0) {
            return ['rows' => [], 'total' => $total];
        }
        $rows = $build()->orderBy('create_time', 'asc')->offset($skip)->limit($take)->get()->all();
        return ['rows' => array_map([self::class, 'mapConfigRow'], $rows), 'total' => $total];
    }

    // ========== 私有辅助 ==========

    // file 记录行：snake -> camel，config_id/size 转 int，时间 ISO-8601 UTC
    private static function mapFileRow(object $row): array
    {
        return [
            'id' => (int) $row->id,
            'configId' => (int) $row->config_id,
            'name' => $row->name,
            'path' => $row->path,
            'url' => $row->url,
            'type' => $row->type,
            'size' => (int) $row->size,
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
        ];
    }

    // file_config 行：config JSON 解析为对象，master 保持字符串
    private static function mapConfigRow(object $row): array
    {
        return [
            'id' => (int) $row->id,
            'name' => $row->name,
            'storage' => $row->storage,
            'config' => self::maskConfig(self::decodeConfig($row->config)),
            'master' => $row->master,
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
        ];
    }

    // config 内密钥子键出参打码（accessKey/secretKey/password），endpoint/bucket/host 等仍可见（对齐 NestJS maskConfig）
    private static function maskConfig(array $config): array
    {
        foreach (['accessKey', 'secretKey', 'password'] as $key) {
            if (!empty($config[$key])) {
                $config[$key] = '******';
            }
        }
        return $config;
    }

    // 更新时 config 内密钥子键若留空/打码值(纯 * 串)，保持原值不覆盖（对齐 NestJS mergeConfigSecrets/isMaskedOrEmpty）
    private static function mergeConfigSecrets(array $incoming, array $existing): array
    {
        foreach (['accessKey', 'secretKey', 'password'] as $key) {
            if (self::isMaskedOrEmpty($incoming[$key] ?? null)) {
                $incoming[$key] = $existing[$key] ?? null;
            }
        }
        return $incoming;
    }

    // 打码值(纯 * 串)或留空视为「不修改」（对齐 NestJS isMaskedOrEmpty）
    private static function isMaskedOrEmpty(?string $value): bool
    {
        return $value === null || $value === '' || preg_match('/^\*+$/', $value) === 1;
    }

    // 解析 config JSON 列为关联数组（DB 列已是字符串）
    private static function decodeConfig($config): array
    {
        if (is_array($config)) {
            return $config;
        }
        $arr = json_decode((string) $config, true);
        return is_array($arr) ? $arr : [];
    }

    // 提取扩展名（含点），复刻 Node path.extname：取 basename 最后一个 '.' 起的子串；无点或以点开头返回 ''
    private static function extname(string $name): string
    {
        $base = basename($name);
        $pos = strrpos($base, '.');
        if ($pos === false || $pos === 0) {
            return '';
        }
        return substr($base, $pos);
    }

    // id 数组规范化：转 int 去非正
    private static function normalizeIds(array $idArr): array
    {
        return array_values(array_filter(array_map('intval', $idArr), fn ($v) => $v > 0));
    }

    // DB datetime -> ISO-8601 毫秒 + Z（与 ConfigService/PostService.toIso 完全一致）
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
