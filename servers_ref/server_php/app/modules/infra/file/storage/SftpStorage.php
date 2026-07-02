<?php

namespace app\modules\infra\file\storage;

use app\common\ApiException;

// SFTP 存储（依赖 phpseclib/phpseclib）。每次操作新建连接。端口默认 22
class SftpStorage implements Storage
{
    public function __construct(private readonly array $config)
    {
        if (!class_exists('\\phpseclib3\\Net\\SFTP')) {
            throw new ApiException('缺少可选依赖 phpseclib/phpseclib，无法使用 sftp 存储');
        }
    }

    public function upload(string $storagePath, string $content, string $mime): string
    {
        $sftp = $this->connect();
        $remote = StorageFactory::joinPosix($this->config['basePath'] ?? null, $storagePath);
        $sftp->mkdir(dirname($remote), -1, true);
        $sftp->put($remote, $content);
        return StorageFactory::buildUrl($this->config, $storagePath);
    }

    public function delete(string $storagePath): void
    {
        $sftp = $this->connect();
        $sftp->delete(StorageFactory::joinPosix($this->config['basePath'] ?? null, $storagePath));
    }

    public function getContent(string $storagePath): string
    {
        $sftp = $this->connect();
        $content = $sftp->get(StorageFactory::joinPosix($this->config['basePath'] ?? null, $storagePath));
        if ($content === false) {
            throw new ApiException('文件不存在');
        }
        return (string) $content;
    }

    private function connect(): object
    {
        $sftpClass = '\\phpseclib3\\Net\\SFTP';
        $sftp = new $sftpClass($this->config['host'] ?? '', (int) ($this->config['port'] ?? 22));
        if (!$sftp->login($this->config['username'] ?? '', $this->config['password'] ?? '')) {
            throw new ApiException('SFTP 登录失败');
        }
        return $sftp;
    }
}
