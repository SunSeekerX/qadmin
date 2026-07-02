<?php

use Webman\Route;
use app\modules\common\UploadController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 通用上传：JWT 即可（对齐 NestJS common/upload.controller.ts）。前端 FileUpload/ImageUpload 组件打到 /common/upload
Route::post('/common/upload', [UploadController::class, 'uploadFile']);
Route::post('/common/uploads', [UploadController::class, 'uploadFiles']);
