<?php

namespace app\common;

use Throwable;
use Webman\Exception\ExceptionHandlerInterface;
use Webman\Http\Request;
use Webman\Http\Response;
use support\Log;

// 全局异常 -> AjaxResult。对齐 NestJS AllExceptionsFilter
class ExceptionHandler implements ExceptionHandlerInterface
{
    public function report(Throwable $e): void
    {
        // 非业务异常打印完整堆栈（CH 不可用已在 ClickHouse 客户端记堆栈，此处不重复刷）
        if (!$e instanceof ApiException && !$e instanceof ClickHouseUnavailableException) {
            Log::error((string) $e);
        }
    }

    public function render(Request $request, Throwable $e): Response
    {
        // ClickHouse 不可用：真实 HTTP 503 + body code 503，对齐 NestJS filter（不伪装 200/空/0）
        if ($e instanceof ClickHouseUnavailableException) {
            $body = ['code' => 503, 'msg' => $e->getMessage()];
            return new Response(503, ['Content-Type' => 'application/json; charset=utf-8'], json_encode($body, JSON_UNESCAPED_UNICODE));
        }
        if ($e instanceof ApiException) {
            // 信封 {code, msg, errCode?}：code 粗粒度状态码，errCode 语言无关语义码（仅 bizError 抛出时带）
            $body = ['code' => $e->getErrCode(), 'msg' => $e->getMessage()];
            $bizCode = $e->getBizCode();
            if ($bizCode !== null) {
                $body['errCode'] = $bizCode;
            }
            return new Response($e->getHttpStatus(), ['Content-Type' => 'application/json; charset=utf-8'], json_encode($body, JSON_UNESCAPED_UNICODE));
        }
        // 其他异常：http 500 + body code 500，msg 用异常信息
        $body = ['code' => 500, 'msg' => $e->getMessage() ?: 'Internal Server Error'];
        return new Response(500, ['Content-Type' => 'application/json; charset=utf-8'], json_encode($body, JSON_UNESCAPED_UNICODE));
    }
}
