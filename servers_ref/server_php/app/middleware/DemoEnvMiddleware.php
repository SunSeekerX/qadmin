<?php

namespace app\middleware;

use Webman\MiddlewareInterface;
use Webman\Http\Request;
use Webman\Http\Response;
use app\common\Env;
use app\common\ApiException;

// 演示环境拦截非 GET 写操作，放行 login/logout。对齐 NestJS DemoEnvironmentGuard
class DemoEnvMiddleware implements MiddlewareInterface
{
    public function process(Request $request, callable $handler): Response
    {
        if (!Env::isDemo()) {
            return $handler($request);
        }
        $prefix = Env::apiGlobalPrefix();
        $allow = ["$prefix/login", "$prefix/logout"];
        $heartbeat = $request->method() === 'POST' && $request->path() === "$prefix/session/heartbeat";
        if (!$heartbeat && strtolower($request->method()) !== 'get' && !in_array($request->path(), $allow, true)) {
            throw new ApiException('演示环境,不允许操作');
        }
        return $handler($request);
    }
}
