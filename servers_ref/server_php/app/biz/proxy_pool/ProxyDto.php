<?php

namespace app\biz\proxy_pool;

use app\common\ApiException;

// 代理池请求体校验：复刻 class-validator 规则 + transform（字符串数字 -> number）
// whitelist 语义：只取白名单字段；校验失败 -> ApiException(msg, 400)
class ProxyDto
{
    // ========== 代理 CRUD ==========

    // CreateProxyDto：name/url 必填 string；baseWeight/tier 可选 number；transportConfig 可选对象；到期字段可选
    public static function createProxy(array $body): array
    {
        $dto = [];
        $dto['name'] = self::requireString($body['name'] ?? null, '代理名称');
        $dto['url'] = self::requireString($body['url'] ?? null, '代理地址');
        self::pickOptionalString($body, 'remark', $dto);
        self::pickOptionalNumber($body, 'baseWeight', $dto);
        self::pickOptionalNumber($body, 'tier', $dto);
        self::pickOptionalTransport($body, 'transportConfig', $dto);
        self::pickExpiryFields($body, $dto);
        return $dto;
    }

    // UpdateProxyDto：全部可选；status 枚举 1/2/3
    public static function updateProxy(array $body): array
    {
        $dto = [];
        self::pickOptionalString($body, 'name', $dto);
        self::pickOptionalString($body, 'url', $dto);
        if (array_key_exists('status', $body) && $body['status'] !== null) {
            $status = self::toNumber($body['status']);
            if (!in_array((int) $status, [1, 2, 3], true)) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto['status'] = (int) $status;
        }
        self::pickOptionalString($body, 'remark', $dto);
        self::pickOptionalNumber($body, 'baseWeight', $dto);
        self::pickOptionalNumber($body, 'tier', $dto);
        self::pickOptionalTransport($body, 'transportConfig', $dto);
        self::pickExpiryFields($body, $dto);
        return $dto;
    }

    // QueryProxyDto：name?/status?/isHealthy?/groupId?
    public static function queryProxy(array $query): array
    {
        $dto = [];
        if (isset($query['name']) && $query['name'] !== '') {
            $dto['name'] = (string) $query['name'];
        }
        foreach (['status', 'isHealthy', 'groupId'] as $f) {
            if (isset($query[$f]) && $query[$f] !== '') {
                $dto[$f] = (int) self::toNumber($query[$f]);
            }
        }
        return $dto;
    }

    // ========== 分组 ==========

    public static function createGroup(array $body): array
    {
        $dto = [];
        $dto['name'] = self::requireString($body['name'] ?? null, '分组名称');
        self::pickOptionalString($body, 'description', $dto);
        self::pickOptionalNumber($body, 'status', $dto);
        self::pickOptionalNumber($body, 'sort', $dto);
        self::pickOptionalTransport($body, 'transportConfig', $dto);
        return $dto;
    }

    public static function updateGroup(array $body): array
    {
        $dto = [];
        self::pickOptionalString($body, 'name', $dto);
        self::pickOptionalString($body, 'description', $dto);
        self::pickOptionalNumber($body, 'status', $dto);
        self::pickOptionalNumber($body, 'sort', $dto);
        self::pickOptionalTransport($body, 'transportConfig', $dto);
        return $dto;
    }

    // ========== TLS 指纹 ==========

    public static function createTlsProfile(array $body): array
    {
        $dto = [];
        $dto['name'] = self::requireString($body['name'] ?? null, '配置名称');
        foreach (['description', 'ciphers', 'ecdhCurve', 'sigalgs', 'minVersion', 'maxVersion'] as $f) {
            self::pickOptionalString($body, $f, $dto);
        }
        if (array_key_exists('alpnProtocols', $body) && $body['alpnProtocols'] !== null) {
            if (!is_array($body['alpnProtocols'])) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto['alpnProtocols'] = array_values(array_map('strval', $body['alpnProtocols']));
        }
        return $dto;
    }

    // UpdateTlsFingerprintProfileDto extends Create：额外 status/sort
    public static function updateTlsProfile(array $body): array
    {
        $dto = self::createTlsProfile($body);
        // create 要求 name 必填；update 同样要求（NestJS 用同名 DTO 继承，name 仍 @IsString 必填）
        self::pickOptionalNumber($body, 'status', $dto);
        self::pickOptionalNumber($body, 'sort', $dto);
        return $dto;
    }

    public static function testTlsProfile(array $body): array
    {
        $dto = ['host' => self::requireString($body['host'] ?? null, '目标主机')];
        if (array_key_exists('port', $body) && $body['port'] !== null) {
            $dto['port'] = (int) self::toNumber($body['port']);
        }
        if (array_key_exists('profileId', $body) && $body['profileId'] !== null) {
            $dto['profileId'] = (int) self::toNumber($body['profileId']);
        }
        return $dto;
    }

    // ========== 工具 ==========

    private static function pickExpiryFields(array $body, array &$dto): void
    {
        // expiresAt：业务时区时间字符串，空串=清除；交给 service 转 UTC
        if (array_key_exists('expiresAt', $body)) {
            $v = $body['expiresAt'];
            if ($v === null || is_string($v)) {
                $dto['expiresAt'] = $v ?? '';
            } else {
                throw new ApiException('参数校验失败', 400);
            }
        }
        self::pickOptionalString($body, 'fallbackMode', $dto);
        if (array_key_exists('backupProxyId', $body) && $body['backupProxyId'] !== null) {
            $dto['backupProxyId'] = (int) self::toNumber($body['backupProxyId']);
        }
        self::pickOptionalNumber($body, 'expiryWarnDays', $dto);
    }

    private static function requireString($v, string $label): string
    {
        if (!is_string($v) || $v === '') {
            throw new ApiException("{$label}不能为空", 400);
        }
        return $v;
    }

    private static function pickOptionalString(array $body, string $key, array &$dto): void
    {
        if (array_key_exists($key, $body) && $body[$key] !== null) {
            if (!is_string($body[$key])) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto[$key] = $body[$key];
        }
    }

    private static function pickOptionalNumber(array $body, string $key, array &$dto): void
    {
        if (array_key_exists($key, $body) && $body[$key] !== null) {
            $dto[$key] = self::toNumber($body[$key]);
        }
    }

    private static function pickOptionalTransport(array $body, string $key, array &$dto): void
    {
        if (array_key_exists($key, $body) && $body[$key] !== null) {
            if (!is_array($body[$key])) {
                throw new ApiException('参数校验失败', 400);
            }
            $dto[$key] = $body[$key];
        }
    }

    // transform @Type(()=>Number)：字符串数字 -> int/float，非数字 -> 400
    public static function toNumber($v): int|float
    {
        if (is_int($v) || is_float($v)) {
            return $v;
        }
        if (is_string($v) && is_numeric($v)) {
            return $v + 0;
        }
        throw new ApiException('参数校验失败', 400);
    }

    // ParseIntPipe：路径标量必须是整数字符串，否则 400
    public static function parseInt($v): int
    {
        if (is_int($v)) {
            return $v;
        }
        if (is_string($v) && preg_match('/^-?\d+$/', $v)) {
            return (int) $v;
        }
        throw new ApiException('Validation failed (numeric string is expected)', 400);
    }

    // CSV 字符串 -> int[]（批量删除路径 :ids 用，对齐 ids.split(',').map(Number)）
    public static function parseIntCsv(string $raw): array
    {
        if ($raw === '') {
            return [];
        }
        $out = [];
        foreach (explode(',', $raw) as $item) {
            $item = trim($item);
            // NestJS 用 Number()，非数字得 NaN；这里非数字直接跳过以保持鲁棒
            if (is_numeric($item)) {
                $out[] = (int) $item;
            }
        }
        return $out;
    }

    // 取 int[] 字段（groupIds/proxyIds），非数组或含非数字 -> 400
    public static function parseIntArray($v): array
    {
        if (!is_array($v)) {
            throw new ApiException('参数校验失败', 400);
        }
        $out = [];
        foreach ($v as $item) {
            if (!is_numeric($item)) {
                throw new ApiException('参数校验失败', 400);
            }
            $out[] = (int) $item;
        }
        return $out;
    }
}
