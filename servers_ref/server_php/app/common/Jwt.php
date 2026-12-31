<?php

namespace app\common;

// JWT HS256，payload 与 NestJS/Go 兼容：{userId, pv, sid, tenantId, iat, exp}
// 手搓 HMAC 编解码（不走 firebase/php-jwt）：跨端 dev 共享 secret(`qadmin-dev-shared-jwt-secret`) 短于
// firebase v7 强制的 256bit 门槛，而 NestJS(jsonwebtoken)/Go 均不做该门槛校验；为保跨端验签一致对齐 NestJS 行为
class Jwt
{
    // claims 对齐 NestJS/Python：{userId, pv, sid, tenantId, iat, exp}
    public static function generate(int $userId, int $pv, string $sessionId, int $tenantId = 0): string
    {
        $now = time();
        $payload = [
            'userId' => $userId,
            'pv' => $pv,
            'sid' => $sessionId,
            'tenantId' => $tenantId,
            'iat' => $now,
            'sat' => $now,
            'idle' => Env::sessionIdleSeconds(),
            'exp' => $now + Env::sessionMaxSeconds(),
        ];
        $header = ['alg' => 'HS256', 'typ' => 'JWT'];
        $segments = self::base64UrlEncode(json_encode($header, JSON_UNESCAPED_SLASHES))
            . '.' . self::base64UrlEncode(json_encode($payload, JSON_UNESCAPED_SLASHES));
        $sig = self::base64UrlEncode(hash_hmac('sha256', $segments, Env::jwtSecret(), true));
        return "$segments.$sig";
    }

    // 正常解析（校验签名 + 过期），失败抛异常。返回关联数组
    public static function parse(string $token): array
    {
        $parts = explode('.', $token);
        if (count($parts) !== 3) {
            throw new \UnexpectedValueException('Wrong number of segments');
        }
        [$h, $p, $sig] = $parts;
        $expected = self::base64UrlEncode(hash_hmac('sha256', "$h.$p", Env::jwtSecret(), true));
        if (!hash_equals($expected, $sig)) {
            throw new \UnexpectedValueException('Signature verification failed');
        }
        $payload = json_decode(self::base64UrlDecode($p), true);
        if (!is_array($payload)) {
            throw new \UnexpectedValueException('Invalid payload');
        }
        if (isset($payload['exp']) && time() >= (int) $payload['exp']) {
            throw new \UnexpectedValueException('Expired token');
        }
        return $payload;
    }

    // 容忍过期的解析：仍校验签名，仅放行 exp 过期（用于 logout 清服务端态）
    public static function parseIgnoreExpiry(string $token): ?array
    {
        $parts = explode('.', $token);
        if (count($parts) !== 3) {
            return null;
        }
        [$h, $p, $sig] = $parts;
        $expected = self::base64UrlEncode(hash_hmac('sha256', "$h.$p", Env::jwtSecret(), true));
        if (!hash_equals($expected, $sig)) {
            return null;
        }
        $payload = json_decode(self::base64UrlDecode($p), true);
        return is_array($payload) ? $payload : null;
    }

    private static function base64UrlEncode(string $data): string
    {
        return rtrim(strtr(base64_encode($data), '+/', '-_'), '=');
    }

    private static function base64UrlDecode(string $data): string
    {
        return base64_decode(strtr($data, '-_', '+/')) ?: '';
    }
}
