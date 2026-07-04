<?php

namespace app\middleware;

use Webman\MiddlewareInterface;
use Webman\Http\Request;
use Webman\Http\Response;
use app\common\Logger;
use app\common\RouteAttr;
use app\common\attributes\OperLog;
use app\modules\monitor\log\LogService;

// 操作日志：执行后按响应结果落 oper_log，对齐 NestJS OperationLogInterceptor。非热路径，落库失败仅打印堆栈
class OperationLogMiddleware implements MiddlewareInterface
{
    public function process(Request $request, callable $handler): Response
    {
        $response = $handler($request);
        if (!$request->controller || !$request->userId) {
            return $response;
        }
        $attr = RouteAttr::get($request, OperLog::class);
        if (!$attr) {
            return $response;
        }
        $body = json_decode($response->rawBody(), true);
        try {
            LogService::addOperLog($request, $attr, is_array($body) ? $body : []);
        } catch (\Throwable $e) {
            Logger::error('oper_log', (string) $e);
        }
        return $response;
    }
}
