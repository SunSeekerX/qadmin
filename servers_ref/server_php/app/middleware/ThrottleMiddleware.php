<?php

namespace app\middleware;

use Webman\MiddlewareInterface;
use Webman\Http\Request;
use Webman\Http\Response;
use support\Redis;
use app\common\ApiException;

// 全局限流：每 IP 固定窗口 6000 次/60s，对齐 NestJS ThrottlerModule(ttl 60000ms, limit 6000)
// 运行态计数，per-backend；超限抛 429
class ThrottleMiddleware implements MiddlewareInterface
{
    const LIMIT = 6000;
    const WINDOW = 60;

    public function process(Request $request, callable $handler): Response
    {
        $ip = $request->getRealIp();
        $win = intdiv(time(), self::WINDOW);
        $key = "qadmin:throttle:{$ip}:{$win}";
        $n = (int) Redis::incr($key);
        if ($n === 1) {
            Redis::expire($key, self::WINDOW);
        }
        if ($n > self::LIMIT) {
            throw new ApiException('请求过于频繁，请稍后再试', 429);
        }
        return $handler($request);
    }
}
