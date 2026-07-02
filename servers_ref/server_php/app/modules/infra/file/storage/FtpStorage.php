<?php

namespace app\modules\infra\file\storage;

use app\common\ApiException;

// FTP 存储（依赖 ext-ftp）。每次操作开/关一个连接，避免共享连接状态。端口默认 21
class FtpStorage implements Storage
{
    public function __construct(private readonly array $config)
    {
        if (!function_exists('ftp_connect')) {
            throw new ApiException('缺少可选依赖 ext-ftp，无法使用 ftp 存储');
        }
    }

    // 上传：ensureDir(远端目录) 后 ftp_put，URL = buildUrl(原始 storagePath)
    public function upload(string $storagePath, string $content, string $mime): string
    {
        $conn = $this->open();
        try {
            $remote = StorageFactory::joinPosix($this->config['basePath'] ?? null, $storagePath);
            $this->ensureDir($conn, dirname($remote));
            $tmp = tmpfile();
            $meta = stream_get_meta_data($tmp);
            file_put_contents($meta['uri'], $content);
            ftp_put($conn, $remote, $meta['uri'], FTP_BINARY);
            return StorageFactory::buildUrl($this->config, $storagePath);
        } finally {
            ftp_close($conn);
        }
    }

    public function delete(string $storagePath): void
    {
        $conn = $this->open();
        try {
            @ftp_delete($conn, StorageFactory::joinPosix($this->config['basePath'] ?? null, $storagePath));
        } finally {
            ftp_close($conn);
        }
    }

    public function getContent(string $storagePath): string
    {
        $conn = $this->open();
        try {
            $tmp = tmpfile();
            $meta = stream_get_meta_data($tmp);
            ftp_get($conn, $meta['uri'], StorageFactory::joinPosix($this->config['basePath'] ?? null, $storagePath), FTP_BINARY);
            $content = file_get_contents($meta['uri']);
            if ($content === false) {
                throw new ApiException('文件不存在');
            }
            return $content;
        } finally {
            ftp_close($conn);
        }
    }

    // 开连接 + 登录 + 被动模式
    private function open()
    {
        $conn = ftp_connect($this->config['host'] ?? '', (int) ($this->config['port'] ?? 21));
        if (!$conn) {
            throw new ApiException('FTP 连接失败');
        }
        ftp_login($conn, $this->config['username'] ?? '', $this->config['password'] ?? '');
        // separate transfer host 控制（对齐 NestJS allowSeparateTransferHost）：false=忽略 PASV 返回 IP 复用控制连接 host(拒绝 FTP bounce/SSRF)，默认拒绝，仅显式 true 放开
        ftp_set_option($conn, FTP_USEPASVADDRESS, ($this->config['allowSeparateTransferHost'] ?? null) === true);
        ftp_pasv($conn, true);
        return $conn;
    }

    // 递归创建远端目录（逐级 chdir，失败则 mkdir）
    private function ensureDir($conn, string $dir): void
    {
        if ($dir === '' || $dir === '.' || $dir === '/') {
            return;
        }
        $path = '';
        foreach (explode('/', trim($dir, '/')) as $part) {
            $path .= '/' . $part;
            if (!@ftp_chdir($conn, $path)) {
                @ftp_mkdir($conn, $path);
            }
        }
        @ftp_chdir($conn, '/');
    }
}
