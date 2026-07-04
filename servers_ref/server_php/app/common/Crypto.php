<?php

namespace app\common;

// 加密/哈希工具，与 NestJS SharedService + crypto.ts 对齐
class Crypto
{
    public static function hashBcrypt(string $password): string
    {
        return password_hash($password, PASSWORD_BCRYPT);
    }

    public static function checkBcrypt(string $password, string $hashed): bool
    {
        return password_verify($password, $hashed);
    }

    // 字段级 AES-256-GCM，对齐 crypto.ts：base64(iv[12] + tag[16] + 密文)
    public static function fieldEncrypt(?string $plain): ?string
    {
        if ($plain === null || $plain === '') {
            return $plain;
        }
        $key = hash('sha256', Env::fieldEncryptKey(), true);
        $iv = random_bytes(12);
        $tag = '';
        $cipher = openssl_encrypt($plain, 'aes-256-gcm', $key, OPENSSL_RAW_DATA, $iv, $tag);
        return base64_encode($iv . $tag . $cipher);
    }

    // 解密失败（历史明文/换密钥）原样返回并打印堆栈
    public static function fieldDecrypt(?string $stored): ?string
    {
        if ($stored === null || $stored === '') {
            return $stored;
        }
        try {
            $raw = base64_decode($stored, true);
            if ($raw === false || strlen($raw) < 28) {
                return $stored;
            }
            $key = hash('sha256', Env::fieldEncryptKey(), true);
            $iv = substr($raw, 0, 12);
            $tag = substr($raw, 12, 16);
            $cipher = substr($raw, 28);
            $plain = openssl_decrypt($cipher, 'aes-256-gcm', $key, OPENSSL_RAW_DATA, $iv, $tag);
            return $plain === false ? $stored : $plain;
        } catch (\Throwable $e) {
            Logger::error('crypto', (string) $e);
            return $stored;
        }
    }

    // nanoid 风格 URL-safe ID（默认 21 位），对齐 NestJS generateUUID 用途
    public static function uuid(int $size = 21): string
    {
        $alphabet = 'useandom-26T198340PX75pxJACKVERYMINDBUSHWOLF_GQZbfghjklqvwyzrict';
        $bytes = random_bytes($size);
        $id = '';
        for ($i = 0; $i < $size; $i++) {
            $id .= $alphabet[ord($bytes[$i]) & 63];
        }
        return $id;
    }

    // 指定字符集随机串
    public static function randomValue(int $length, string $alphabet = '1234567890qwertyuiopasdfghjklzxcvbnmQWERTYUIOPASDFGHJKLZXCVBNM'): string
    {
        $max = strlen($alphabet) - 1;
        $out = '';
        for ($i = 0; $i < $length; $i++) {
            $out .= $alphabet[random_int(0, $max)];
        }
        return $out;
    }
}
