<?php

namespace app\common;

use app\modules\infra\file\storage\LocalStorage;

// 上传安全 + 本地落盘，逐字对齐 NestJS common/upload.controller.ts(uploadFileFilter/UPLOAD_MAX_FILE_SIZE) + shared/file_storage.ts(saveLocalUpload)
// 用户态上传（common/upload + 头像）统一走此本地落盘：扩展名白名单 + 20MB 限制 + 服务端 UUID 命名（丢弃客户端文件名防穿越/覆盖）
class UploadSecurity
{
    const MAX_FILE_SIZE = 20971520; // 20 * 1024 * 1024

    // 通用上传白名单：图片 + 常见文档；显式挡 .html/.svg/.js/可执行等（同源静态托管下可被利用做 XSS/钓鱼）
    const ALLOWED_EXTS = [
        'jpg', 'jpeg', 'png', 'gif', 'webp', 'bmp', 'ico',
        'pdf', 'doc', 'docx', 'xls', 'xlsx', 'ppt', 'pptx', 'csv', 'txt', 'zip',
    ];

    // 校验扩展名白名单（非白名单含无扩展名一律拒绝）；返回小写扩展名（不含点）
    public static function assertExt(string $originalName): string
    {
        $dot = strrpos($originalName, '.');
        $ext = $dot !== false ? strtolower(substr($originalName, $dot + 1)) : '';
        if (!in_array($ext, self::ALLOWED_EXTS, true)) {
            throw new ApiException('不支持的上传文件类型: ' . ($ext !== '' ? '.' . $ext : '无扩展名'));
        }
        return $ext;
    }

    // 校验大小
    public static function assertSize(int $size): void
    {
        if ($size > self::MAX_FILE_SIZE) {
            throw new ApiException('文件大小超过限制（最大 20MB）');
        }
    }

    // 校验白名单 + 大小后，按 yyyy/MM/dd/UUID.ext 落盘到共享上传目录，返回 /upload 前缀可访问路径（丢弃客户端文件名）
    // $file: Webman UploadFile。$mime 用于无扩展名时兜底（对齐 NestJS）
    public static function saveLocalUpload($file): string
    {
        $originalName = $file->getUploadName();
        $ext = self::assertExt($originalName);
        self::assertSize((int) $file->getSize());
        // 进程恒 UTC，按 UTC 日期分桶（对齐 NestJS file_storage.ts DateTime.now() under TZ=UTC）
        $storagePath = date('Y/m/d') . '/' . self::uuid() . '.' . $ext;
        $storage = new LocalStorage(['basePath' => Env::uploadPath(), 'domain' => '/upload']);
        return $storage->upload($storagePath, file_get_contents($file->getRealPath()), $file->getUploadMimeType());
    }

    // RFC 4122 v4 UUID
    private static function uuid(): string
    {
        $data = random_bytes(16);
        $data[6] = chr((ord($data[6]) & 0x0f) | 0x40);
        $data[8] = chr((ord($data[8]) & 0x3f) | 0x80);
        return vsprintf('%s%s-%s-%s-%s-%s%s%s', str_split(bin2hex($data), 4));
    }
}
