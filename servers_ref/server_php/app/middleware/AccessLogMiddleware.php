<?php

namespace app\middleware;

use Webman\MiddlewareInterface;
use Webman\Http\Request;
use Webman\Http\Response;
use support\Log;
use app\common\ApiException;
use app\modules\infra\api_log\ApiLogCapture;

// 请求耗时日志 + API 访问日志落库（infra/api_log 采集）
// 最外层中间件：包裹整条链，捕获 handler 抛出的异常以记录 5xx 错误日志后原样重抛
// 对齐 NestJS ApiAccessLogInterceptor 的 tap({next, error}) + AllExceptionsFilter.errorResult
class AccessLogMiddleware implements MiddlewareInterface
{
    public function process(Request $request, callable $handler): Response
    {
        $start = microtime(true);
        $capture = ApiLogCapture::enabled();
        try {
            $response = $handler($request);
        } catch (\Throwable $err) {
            // handler 抛异常：先按异常推导 status/code/msg 记录，再重抛交全局异常处理器渲染
            if ($capture) {
                $ms = (int) round((microtime(true) - $start) * 1000);
                [$status, $code, $msg] = self::errorResult($err);
                ApiLogCapture::record($request, $ms, $status, $code, $msg, $err);
            }
            throw $err;
        }
        $ms = round((microtime(true) - $start) * 1000, 2);
        Log::info(sprintf('%s %s -> %d (%sms) %s', $request->method(), $request->path(), $response->getStatusCode(), $ms, $request->getRealIp()));

        // 正常返回：status=HTTP 状态，resultCode/resultMsg 取响应 envelope 的 code/msg
        if ($capture) {
            [$code, $msg] = self::envelopeCodeMsg($response);
            ApiLogCapture::record($request, (int) round($ms), $response->getStatusCode(), $code, $msg, null);
        }
        return $response;
    }

    // 从异常推导 [httpStatus, envelopeCode, msg]，对齐 ExceptionHandler::render
    private static function errorResult(\Throwable $err): array
    {
        if ($err instanceof ApiException) {
            return [$err->getHttpStatus(), $err->getErrCode(), $err->getMessage()];
        }
        return [500, 500, $err->getMessage() ?: 'Internal Server Error'];
    }

    // 从响应体读 envelope 的 code/msg；非 JSON（如导出二进制）兜底 code=200 msg=Ok
    private static function envelopeCodeMsg(Response $response): array
    {
        $body = json_decode((string) $response->rawBody(), true);
        if (!is_array($body)) {
            return [200, 'Ok'];
        }
        $code = isset($body['code']) && is_numeric($body['code']) ? (int) $body['code'] : 200;
        $msg = isset($body['msg']) ? (string) $body['msg'] : 'Ok';
        return [$code, $msg];
    }
}
