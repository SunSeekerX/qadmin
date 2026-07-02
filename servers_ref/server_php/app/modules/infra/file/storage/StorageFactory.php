<?php

namespace app\modules\infra\file\storage;

// 存储策略工厂 + URL/路径拼接辅助，对齐 NestJS createStorage/joinPosix/buildUrl
// URL 拼接（去尾斜杠/去头斜杠）必须与 NestJS 完全一致，保证多端写同一桶/目录时 URL 相同
class StorageFactory
{
    // 按存储类型创建策略（s3/ftp/sftp，其余含 local/unknown 落 LocalStorage）
    public static function create(string $storage, array $config): Storage
    {
        if ($storage === 's3') {
            return new S3Storage($config);
        }
        if ($storage === 'ftp') {
            return new FtpStorage($config);
        }
        if ($storage === 'sftp') {
            return new SftpStorage($config);
        }
        return new LocalStorage($config);
    }

    // 拼接远程路径：basePath 去尾斜杠 + '/' + storagePath 去头斜杠；basePath 空则仅 rel（POSIX 风格）
    public static function joinPosix(?string $basePath, string $storagePath): string
    {
        $base = preg_replace('#/+$#', '', $basePath ?? '');
        $rel = preg_replace('#^/+#', '', $storagePath);
        return $base !== '' ? "$base/$rel" : $rel;
    }

    // 拼接访问 URL：domain 去尾斜杠 + '/' + storagePath
    public static function buildUrl(array $config, string $storagePath): string
    {
        $domain = preg_replace('#/+$#', '', $config['domain'] ?? '');
        return "$domain/$storagePath";
    }
}
