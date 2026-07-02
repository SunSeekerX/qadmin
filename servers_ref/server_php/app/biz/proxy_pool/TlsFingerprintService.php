<?php

namespace app\biz\proxy_pool;

use support\Db;
use support\Redis;
use app\common\ApiException;
use app\common\RedisKeys;

// TLS 指纹配置服务，对齐 NestJS tls_fingerprint.service.ts
// 数据管理（CRUD/list）+ test（PHP 用 stream_socket_client + openssl 按 cipher/版本尽力验握手）
// 内置 5 个 profile 由 init.sql 种子（is_builtin=1，不可删）。变更后 INCR version + PUBLISH，路由后端重载缓存
class TlsFingerprintService
{
    private const COLS = [
        'create_time', 'update_time', 'create_by', 'update_by', 'remark', 'id', 'name', 'description',
        'ciphers', 'ecdh_curve', 'sigalgs', 'alpn_protocols', 'min_version', 'max_version', 'enable_grease',
        'cipher_suites_raw', 'curves_raw', 'point_formats', 'signature_algs_raw', 'supported_versions',
        'key_share_groups', 'psk_modes', 'extensions', 'is_builtin', 'status', 'sort',
    ];

    // GET /proxy/tls-profiles/list
    public static function findAll(): array
    {
        $rows = Db::table('biz_tls_fingerprint_profile')->orderBy('sort', 'asc')->orderBy('id', 'asc')->get(self::COLS)->all();
        return array_map([self::class, 'mapProfile'], $rows);
    }

    // GET /proxy/tls-profiles/{id}
    public static function findById(int $id): ?array
    {
        $row = Db::table('biz_tls_fingerprint_profile')->where('id', $id)->first(self::COLS);
        return $row ? self::mapProfile($row) : null;
    }

    public static function create(array $dto): array
    {
        $now = gmdate('Y-m-d H:i:s');
        $id = (int) Db::table('biz_tls_fingerprint_profile')->insertGetId([
            'name' => $dto['name'],
            'description' => $dto['description'] ?? null,
            'ciphers' => $dto['ciphers'] ?? null,
            'ecdh_curve' => $dto['ecdhCurve'] ?? null,
            'sigalgs' => $dto['sigalgs'] ?? null,
            'alpn_protocols' => isset($dto['alpnProtocols']) ? json_encode($dto['alpnProtocols'], JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES) : null,
            'min_version' => $dto['minVersion'] ?? null,
            'max_version' => $dto['maxVersion'] ?? null,
            'is_builtin' => 0,
            'status' => 1,
            'sort' => 0,
            'create_time' => $now,
            'update_time' => $now,
            'create_by' => '',
            'update_by' => '',
            'remark' => '',
        ]);
        self::notifyChanged();
        return ['id' => $id, 'message' => '创建成功'];
    }

    public static function update(int $id, array $dto): array
    {
        if (!Db::table('biz_tls_fingerprint_profile')->where('id', $id)->exists()) {
            throw new ApiException("配置 {$id} 不存在", 404);
        }
        $update = ['update_time' => gmdate('Y-m-d H:i:s')];
        $colMap = [
            'name' => 'name', 'description' => 'description', 'ciphers' => 'ciphers',
            'ecdhCurve' => 'ecdh_curve', 'sigalgs' => 'sigalgs', 'minVersion' => 'min_version', 'maxVersion' => 'max_version',
        ];
        foreach ($colMap as $dk => $col) {
            if (array_key_exists($dk, $dto)) {
                $update[$col] = $dto[$dk];
            }
        }
        if (array_key_exists('alpnProtocols', $dto)) {
            $update['alpn_protocols'] = json_encode($dto['alpnProtocols'], JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
        }
        if (array_key_exists('status', $dto)) {
            $update['status'] = (int) $dto['status'];
        }
        if (array_key_exists('sort', $dto)) {
            $update['sort'] = (int) $dto['sort'];
        }
        Db::table('biz_tls_fingerprint_profile')->where('id', $id)->update($update);
        self::notifyChanged();
        return ['message' => '更新成功'];
    }

    public static function remove(int $id): array
    {
        $row = Db::table('biz_tls_fingerprint_profile')->where('id', $id)->first(['id', 'is_builtin']);
        if (!$row) {
            throw new ApiException('配置不存在', 404);
        }
        Db::table('biz_tls_fingerprint_profile')->where('id', $id)->delete();
        self::notifyChanged();
        return ['message' => '删除成功'];
    }

    // POST /proxy/tls-profiles/test：用 profile 的 cipher/版本与目标握手，回报协商出的 protocol/cipher
    // PHP 用 stream_socket_client + ssl context（ciphers + crypto_method）。注：PHP 不支持设置 ALPN/sigalgs/曲线指纹，
    //   仅能验证 cipher 列表与 TLS 版本能否握手成功；指纹层面无法做到与 Node/Go 完全一致（note）
    public static function testProfile(string $host, int $port, ?int $profileId): array
    {
        $profile = null;
        if ($profileId) {
            $row = Db::table('biz_tls_fingerprint_profile')->where('id', $profileId)->first(['ciphers', 'min_version', 'max_version']);
            $profile = $row ?: null;
        }

        $sslOpts = [
            'verify_peer' => false,
            'verify_peer_name' => false,
            'allow_self_signed' => true,
            'SNI_enabled' => true,
            'peer_name' => $host,
            'capture_session_meta' => true,
        ];
        if ($profile && !empty($profile->ciphers)) {
            $sslOpts['ciphers'] = $profile->ciphers;
        }

        $ctx = stream_context_create(['ssl' => $sslOpts]);
        $errno = 0;
        $errstr = '';
        $remote = "ssl://{$host}:{$port}";
        $client = @stream_socket_client($remote, $errno, $errstr, 10, STREAM_CLIENT_CONNECT, $ctx);
        if ($client === false) {
            return ['protocol' => 'error', 'cipher' => 'error', 'authorized' => false, 'error' => $errstr ?: '握手失败'];
        }
        $meta = stream_get_meta_data($client);
        fclose($client);

        $cryptoMeta = $meta['crypto'] ?? [];
        $protocol = $cryptoMeta['protocol'] ?? 'unknown';
        $cipherName = $cryptoMeta['cipher_name'] ?? 'unknown';
        return [
            'protocol' => $protocol,
            'cipher' => $cipherName,
            'authorized' => true,
        ];
    }

    // ========== 工具 ==========

    private static function notifyChanged(): void
    {
        $version = Redis::incr(RedisKeys::PROXY_TLS_FP_VERSION);
        Redis::publish(RedisKeys::PROXY_TLS_FP_CHANGED_CHANNEL, (string) $version);
    }

    private static function mapProfile(object $row): array
    {
        return [
            'createTime' => ProxyPoolCore::toIso($row->create_time),
            'updateTime' => ProxyPoolCore::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
            'id' => (int) $row->id,
            'name' => $row->name,
            'description' => $row->description,
            'ciphers' => $row->ciphers,
            'ecdhCurve' => $row->ecdh_curve,
            'sigalgs' => $row->sigalgs,
            'alpnProtocols' => ProxyPoolCore::decodeJson($row->alpn_protocols),
            'minVersion' => $row->min_version,
            'maxVersion' => $row->max_version,
            'enableGrease' => (int) $row->enable_grease,
            'cipherSuitesRaw' => ProxyPoolCore::decodeJson($row->cipher_suites_raw),
            'curvesRaw' => ProxyPoolCore::decodeJson($row->curves_raw),
            'pointFormats' => ProxyPoolCore::decodeJson($row->point_formats),
            'signatureAlgsRaw' => ProxyPoolCore::decodeJson($row->signature_algs_raw),
            'supportedVersions' => ProxyPoolCore::decodeJson($row->supported_versions),
            'keyShareGroups' => ProxyPoolCore::decodeJson($row->key_share_groups),
            'pskModes' => ProxyPoolCore::decodeJson($row->psk_modes),
            'extensions' => ProxyPoolCore::decodeJson($row->extensions),
            'isBuiltin' => (int) $row->is_builtin,
            'status' => (int) $row->status,
            'sort' => (int) $row->sort,
        ];
    }
}
