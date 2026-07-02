<?php

namespace app\modules\common;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\ApiException;
use app\common\UploadSecurity;

// 通用上传控制器（薄壳），逐字对齐 NestJS common/upload.controller.ts
// JWT 即可访问；扩展名白名单 + 20MB 限制 + 服务端 UUID 命名走 UploadSecurity
class UploadController
{
    // 单文件上传：落盘到 uploadPath，返回 fileName（/upload 路径）
    public function uploadFile(Request $request): Response
    {
        $file = $request->file('file');
        if (!$file || !$file->isValid()) {
            throw new ApiException('未接收到上传文件');
        }
        $fileName = UploadSecurity::saveLocalUpload($file);
        return Result::data([
            'fileName' => $fileName,
            'originalname' => $file->getUploadName(),
            'mimetype' => $file->getUploadMimeType(),
            'size' => $file->getSize(),
        ]);
    }

    // 数组文件上传（最多 20 个）
    public function uploadFiles(Request $request): Response
    {
        $files = $request->file('files');
        if (!$files) {
            throw new ApiException('未接收到上传文件');
        }
        $files = is_array($files) ? $files : [$files];
        if (count($files) > 20) {
            throw new ApiException('单次最多上传 20 个文件');
        }
        $payload = [];
        foreach ($files as $file) {
            if (!$file || !$file->isValid()) {
                throw new ApiException('未接收到上传文件');
            }
            $fileName = UploadSecurity::saveLocalUpload($file);
            $payload[] = [
                'fileName' => $fileName,
                'originalname' => $file->getUploadName(),
                'mimetype' => $file->getUploadMimeType(),
                'size' => $file->getSize(),
            ];
        }
        return Result::data($payload);
    }
}
