<?php

namespace app\modules\common;

use support\Response;
use app\common\Request;
use app\common\Env;
use app\common\attributes\PublicRoute;

// 上传文件静态托管，逐字对齐 NestJS main.ts app.useStaticAssets(env.uploadPath, {prefix:'/upload', ...})
// Webman 默认仅托管 public_path，故 UPLOAD_PATH(共享卷 ../../server_data/shared/uploads)需用路由显式服务
// 公开访问（<img>/<a> 无法带 JWT 头）+ nosniff 防 MIME 嗅探 + CSP sandbox 中和同源 HTML/SVG XSS
class StaticController
{
    // GET /upload/{path} —— path 为 UploadSecurity 落盘的 yyyy/MM/dd/uuid.ext
    #[PublicRoute]
    public function serve(Request $request, string $path): Response
    {
        // 路径穿越防护：解码后规范化，拒绝 .. 与绝对路径逃逸出上传根
        $rel = ltrim(rawurldecode($path), '/\\');
        if ($rel === '' || str_contains($rel, '..') || str_contains($rel, "\0")) {
            return new Response(404, [], 'Not Found');
        }
        $base = rtrim(Env::uploadPath(), '/\\');
        $full = $base . '/' . $rel;
        $realBase = realpath($base);
        $realFull = realpath($full);
        if ($realBase === false || $realFull === false || !str_starts_with($realFull, $realBase . DIRECTORY_SEPARATOR)) {
            return new Response(404, [], 'Not Found');
        }
        if (!is_file($realFull)) {
            return new Response(404, [], 'Not Found');
        }
        // Webman 官方文件响应 API 是 response()->file()；自动处理 Content-Type/Last-Modified/304/分段发送
        return response()
            ->withHeaders([
                'X-Content-Type-Options' => 'nosniff',
                'Content-Security-Policy' => "sandbox; default-src 'none'; img-src 'self'",
            ])
            ->file($realFull);
    }
}
