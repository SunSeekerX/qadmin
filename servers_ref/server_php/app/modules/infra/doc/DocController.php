<?php

namespace app\modules\infra\doc;

use Webman\Route;
use support\Response;
use app\common\Request;
use app\common\Env;
use app\common\attributes\PublicRoute;

// API 文档控制器（薄壳）：从 Webman 路由表反射出最小可用 OpenAPI 3 文档 + CDN swagger-ui 渲染
// 对齐 NestJS SwaggerModule，但 PHP 无注解推断 schema，故 body/response 仅给空壳并在 description 注明"schema 简略"
// 两个路由均 #[PublicRoute] 免登录；仅 Env::isOpenDoc() 为真时可访问，否则 404
class DocController
{
    // swagger-ui 页面：CDN 加载 swagger-ui，指向 {prefix}/openapi.json
    #[PublicRoute]
    public function ui(Request $request): Response
    {
        if (!Env::isOpenDoc()) {
            return self::notFound();
        }
        $specUrl = Env::apiGlobalPrefix() . '/openapi.json';
        $html = self::renderHtml($specUrl);
        return new Response(200, ['Content-Type' => 'text/html; charset=utf-8'], $html);
    }

    // OpenAPI 3 文档：遍历路由表生成 paths，按一级路径分组 tag
    #[PublicRoute]
    public function openapi(Request $request): Response
    {
        if (!Env::isOpenDoc()) {
            return self::notFound();
        }
        $spec = self::buildSpec();
        return new Response(200, ['Content-Type' => 'application/json; charset=utf-8'], json_encode($spec, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES | JSON_PRETTY_PRINT));
    }

    // 关闭文档时统一 404（不走 envelope，保持与未注册路由一致的语义）
    private static function notFound(): Response
    {
        return new Response(404, ['Content-Type' => 'text/plain; charset=utf-8'], '404 Not Found');
    }

    // 从 Webman 路由表构建 OpenAPI 3 结构
    private static function buildSpec(): array
    {
        $paths = [];
        foreach (Route::getRoutes() as $route) {
            $rawPath = $route->getPath();
            // 控制器路由才纳入文档；闭包路由（如健康检查）的 callback 不是 [类, 方法]，跳过
            $callback = $route->getCallback();
            if (!is_array($callback) || count($callback) !== 2 || !is_string($callback[0])) {
                continue;
            }
            $openApiPath = self::toOpenApiPath($rawPath);
            $summary = self::shortClass($callback[0]) . '@' . $callback[1];
            $tag = self::tagFromPath($rawPath);
            foreach ($route->getMethods() as $method) {
                $lower = strtolower($method);
                // OpenAPI 不收录 HEAD/OPTIONS 等隐式方法
                if (!in_array($lower, ['get', 'post', 'put', 'delete', 'patch'], true)) {
                    continue;
                }
                $operation = [
                    'summary' => $summary,
                    'tags' => [$tag],
                    'description' => 'schema 简略：从无注解 PHP 路由反射生成，未推断请求体/响应结构',
                    'parameters' => self::pathParams($rawPath),
                    'responses' => ['200' => ['description' => 'Ok（schema 简略）']],
                ];
                // 写操作给空 requestBody（无法推断字段），保留交互入口
                if (in_array($lower, ['post', 'put', 'patch'], true)) {
                    $operation['requestBody'] = [
                        'description' => 'schema 简略：请求体字段未推断',
                        'required' => false,
                        'content' => ['application/json' => ['schema' => ['type' => 'object']]],
                    ];
                }
                $paths[$openApiPath][$lower] = $operation;
            }
        }
        ksort($paths);
        return [
            'openapi' => '3.0.0',
            'info' => [
                'title' => 'qadmin PHP API',
                'description' => 'qadmin Webman 基座 API 文档（从路由表反射生成，schema 简略，仅供联调参考）',
                'version' => '1.0',
            ],
            'servers' => [['url' => '/']],
            'components' => [
                'securitySchemes' => [
                    'bearerAuth' => ['type' => 'http', 'scheme' => 'bearer', 'bearerFormat' => 'JWT'],
                ],
            ],
            'security' => [['bearerAuth' => []]],
            'paths' => $paths,
        ];
    }

    // Webman 路由参数 {id} 已与 OpenAPI {id} 同形，原样返回（兼容正则约束写法 {id:\d+} → {id}）
    private static function toOpenApiPath(string $path): string
    {
        return preg_replace('/\{(\w+)(?::[^}]+)?\}/', '{$1}', $path) ?? $path;
    }

    // 提取路径中的 {param} 作为 OpenAPI path 参数（类型一律 string，schema 简略）
    private static function pathParams(string $path): array
    {
        if (!preg_match_all('/\{(\w+)(?::[^}]+)?\}/', $path, $matches)) {
            return [];
        }
        $params = [];
        foreach ($matches[1] as $name) {
            $params[] = [
                'name' => $name,
                'in' => 'path',
                'required' => true,
                'schema' => ['type' => 'string'],
            ];
        }
        return $params;
    }

    // 按一级业务路径分组：剥掉全局前缀后取第一段（如 system/post/list → system）
    private static function tagFromPath(string $path): string
    {
        $prefix = Env::apiGlobalPrefix();
        $rel = str_starts_with($path, $prefix) ? substr($path, strlen($prefix)) : $path;
        $segments = array_values(array_filter(explode('/', $rel), fn ($s) => $s !== ''));
        return $segments[0] ?? 'root';
    }

    // 取类的短名（去命名空间），如 app\modules\system\post\PostController → PostController
    private static function shortClass(string $fqcn): string
    {
        $pos = strrpos($fqcn, '\\');
        return $pos === false ? $fqcn : substr($fqcn, $pos + 1);
    }

    // 内嵌 swagger-ui（jsdelivr CDN），指向 openapi.json
    private static function renderHtml(string $specUrl): string
    {
        $url = htmlspecialchars($specUrl, ENT_QUOTES);
        return <<<HTML
<!DOCTYPE html>
<html lang="zh-CN">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>qadmin PHP API 文档</title>
  <link rel="stylesheet" href="https://cdn.jsdelivr.net/npm/swagger-ui-dist@5/swagger-ui.css">
</head>
<body>
  <div id="swagger-ui"></div>
  <script src="https://cdn.jsdelivr.net/npm/swagger-ui-dist@5/swagger-ui-bundle.js"></script>
  <script src="https://cdn.jsdelivr.net/npm/swagger-ui-dist@5/swagger-ui-standalone-preset.js"></script>
  <script>
    window.onload = function () {
      window.ui = SwaggerUIBundle({
        url: '{$url}',
        dom_id: '#swagger-ui',
        deepLinking: true,
        presets: [SwaggerUIBundle.presets.apis, SwaggerUIStandalonePreset],
        layout: 'StandaloneLayout',
      });
    };
  </script>
</body>
</html>
HTML;
    }
}
