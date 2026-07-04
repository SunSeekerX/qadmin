<?php

namespace app\modules\infra\file\storage;

use app\common\Env;
use app\common\ApiException;
use app\common\Logger;

// 本地磁盘存储（默认）。WSL 多端共享卷：mkdir 0777 + chmod 0777，让 NestJS/Go/Rust/其他 PHP worker 都能读写
// basePath 缺省时落 Env::uploadPath()（共享上传目录），保证多端读写同一物理目录（对齐项目共享卷约定）
class LocalStorage implements Storage
{
    private string $basePath;

    public function __construct(private readonly array $config)
    {
        $bp = $config['basePath'] ?? '';
        $this->basePath = $bp !== '' ? $bp : Env::uploadPath();
    }

    // 写入磁盘，返回 domain + '/' + storagePath（反斜杠转 '/'）；domain 空则相对路径以 '/' 开头
    public function upload(string $storagePath, string $content, string $mime): string
    {
        $full = self::joinLocal($this->basePath, $storagePath);
        $dir = dirname($full);
        if (!is_dir($dir)) {
            @mkdir($dir, 0777, true);
            @chmod($dir, 0777);
        }
        file_put_contents($full, $content);
        @chmod($full, 0777);
        $domain = $this->config['domain'] ?? '';
        return str_replace('\\', '/', "$domain/$storagePath");
    }

    // 删除：unlink 失败吞掉（文件已不在也算正常），对齐 NestJS catch(console.error)
    public function delete(string $storagePath): void
    {
        $full = self::joinLocal($this->basePath, $storagePath);
        if (is_file($full) && !@unlink($full)) {
            Logger::warning('infra/file', "local delete failed: $full");
        }
    }

    public function getContent(string $storagePath): string
    {
        $full = self::joinLocal($this->basePath, $storagePath);
        $content = @file_get_contents($full);
        if ($content === false) {
            throw new ApiException('文件不存在');
        }
        return $content;
    }

    // path.join(basePath, storagePath) 等价：basePath 空时直接 storagePath
    private static function joinLocal(string $basePath, string $storagePath): string
    {
        if ($basePath === '') {
            return $storagePath;
        }
        return rtrim($basePath, '/\\') . '/' . ltrim($storagePath, '/\\');
    }
}
