<?php

namespace app\middleware;

use Webman\MiddlewareInterface;
use Webman\Http\Request;
use Webman\Http\Response;
use support\Redis;
use app\common\RedisKeys;
use app\common\ApiException;
use app\common\RouteAttr;
use app\common\attributes\RepeatSubmit;

// 防重复提交，对齐 NestJS RepeatSubmitGuard：同用户+方法+路径+请求体在 interval 秒内拦截
class RepeatSubmitMiddleware implements MiddlewareInterface
{
    public function process(Request $request, callable $handler): Response
    {
        if (!$request->controller) {
            return $handler($request);
        }
        $attr = RouteAttr::get($request, RepeatSubmit::class);
        if (!$attr) {
            return $handler($request);
        }
        $uid = $request->userId ?? 'anon';
        $key = RedisKeys::repeatSubmit($uid, $request->method(), $request->path());
        $body = $request->rawBody();
        if (Redis::set($key, $body, 'EX', $attr->interval, 'NX')) {
            return $handler($request);
        }
        if (Redis::get($key) === $body) {
            throw new ApiException($attr->message);
        }
        return $handler($request);
    }
}
