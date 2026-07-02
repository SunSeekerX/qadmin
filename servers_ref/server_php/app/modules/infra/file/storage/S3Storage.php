<?php

namespace app\modules\infra\file\storage;

use app\common\ApiException;

// S3 兼容存储（依赖 aws/aws-sdk-php，未安装时按需报错）。path-style endpoint，region 默认 us-east-1
// URL = (domain || endpoint/bucket) + '/' + storagePath，与 NestJS 完全一致
class S3Storage implements Storage
{
    private object $client;

    public function __construct(private readonly array $config)
    {
        if (!class_exists('\\Aws\\S3\\S3Client')) {
            throw new ApiException('缺少可选依赖 aws/aws-sdk-php，无法使用 s3 存储');
        }
        $clientClass = '\\Aws\\S3\\S3Client';
        $this->client = new $clientClass([
            'version' => 'latest',
            'region' => $config['region'] ?? 'us-east-1',
            'endpoint' => $config['endpoint'] ?? null,
            'use_path_style_endpoint' => true,
            'credentials' => [
                'key' => $config['accessKey'] ?? '',
                'secret' => $config['secretKey'] ?? '',
            ],
        ]);
    }

    public function upload(string $storagePath, string $content, string $mime): string
    {
        $this->client->putObject([
            'Bucket' => $this->config['bucket'] ?? '',
            'Key' => $storagePath,
            'Body' => $content,
            'ContentType' => $mime,
        ]);
        $base = $this->config['domain'] ?? '';
        if ($base === '') {
            $base = ($this->config['endpoint'] ?? '') . '/' . ($this->config['bucket'] ?? '');
        }
        return "$base/$storagePath";
    }

    public function delete(string $storagePath): void
    {
        $this->client->deleteObject([
            'Bucket' => $this->config['bucket'] ?? '',
            'Key' => $storagePath,
        ]);
    }

    public function getContent(string $storagePath): string
    {
        $res = $this->client->getObject([
            'Bucket' => $this->config['bucket'] ?? '',
            'Key' => $storagePath,
        ]);
        return (string) $res['Body'];
    }
}
