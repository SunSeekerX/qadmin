<?php

namespace app\modules\infra\file\storage;

// 文件存储抽象，对齐 NestJS storage/file_storage.ts 的 FileStorage 接口（FileClient 等价）
interface Storage
{
    // 上传返回访问 URL
    public function upload(string $storagePath, string $content, string $mime): string;
    public function delete(string $storagePath): void;
    public function getContent(string $storagePath): string;
}
