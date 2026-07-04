<?php

namespace app\modules\infra\api_log;

use Webman\Http\Request;

use app\common\LogScrub;
use app\common\Logger;

// API 访问日志采集：把单次请求落库到 api_access_log（+5xx 时 api_error_log）
// 对齐 NestJS ApiAccessLogInterceptor.record。由 AccessLogMiddleware 在响应产出后调用
// 全过程吞异常（采集绝不能影响请求本身），对齐 NestJS try/catch + .catch(console.error)
class ApiLogCapture
{
    // 列宽限制（与 DDL 一致）
    private const URL_MAX = 255;
    private const UA_MAX = 512;
    private const MSG_MAX = 512;
    private const TEXT_MAX = 60000;

    // 采集开关：API_ACCESS_LOG_ENABLE=false 关闭（默认开启）
    public static function enabled(): bool
    {
        return getenv('API_ACCESS_LOG_ENABLE') !== 'false';
    }

    // 记录访问日志。$err 非 null 表示请求处理抛了异常（已由全局异常处理器渲染为 $status 响应）
    // $status/$resultCode/$resultMsg 由调用方从最终响应（或异常）推导
    public static function record(
        Request $request,
        int $durationMs,
        int $status,
        int $resultCode,
        string $resultMsg,
        ?\Throwable $err,
    ): void {
        try {
            $userId = $request->userId ?? 0;
            $params = self::buildParams($request);
            $now = gmdate('Y-m-d H:i:s');
            $userIp = self::getReqIP($request);
            $userAgent = self::cut((string) $request->header('user-agent', ''), self::UA_MAX);
            $requestUrl = self::cut(self::originalUrl($request), self::URL_MAX);

            $access = [
                'user_id' => (int) $userId,
                'request_method' => $request->method(),
                'request_url' => $requestUrl,
                'request_params' => $params,
                'user_ip' => self::cut($userIp, 50),
                'user_agent' => $userAgent,
                'status' => $status,
                'result_code' => $resultCode,
                'result_msg' => self::cut($resultMsg, self::MSG_MAX),
                'duration' => $durationMs,
                'create_time' => $now,
            ];
            // fire-and-forget：吞错只打印（热路径，对齐 NestJS .catch(console.error)）
            try {
                ApiLogService::addAccessLog($access);
            } catch (\Throwable $e) {
                Logger::error('api_log', (string) $e);
            }

            // 仅服务端异常（HTTP >=500）写错误日志；业务 ApiException（HTTP 200）属预期不记
            if ($err !== null && $status >= 500) {
                $error = [
                    'user_id' => (int) $userId,
                    'request_method' => $request->method(),
                    'request_url' => $requestUrl,
                    'request_params' => $params,
                    'user_ip' => self::cut($userIp, 50),
                    'user_agent' => $userAgent,
                    'exception_name' => self::cut(self::shortClass($err), self::URL_MAX),
                    'exception_message' => self::cut($err->getMessage(), self::TEXT_MAX),
                    'exception_stack_trace' => self::cut($err->getTraceAsString(), self::TEXT_MAX),
                    'process_status' => '0',
                    'create_time' => $now,
                ];
                try {
                    ApiLogService::addErrorLog($error);
                } catch (\Throwable $e) {
                    Logger::error('api_log', (string) $e);
                }
            }
        } catch (\Throwable $e) {
            // 采集自身异常绝不能冒泡到请求
            Logger::error('api_log', (string) $e);
        }
    }

    // requestParams = JSON({params, query, body}) 截断到 60000（与 oper_log 采集同形）
    // 写库前按字段名 denylist 脱敏（防密码/第三方密钥落 request_params，对齐 NestJS scrubSensitiveData）
    private static function buildParams(Request $request): string
    {
        $payload = LogScrub::scrub([
            'params' => $request->route?->param() ?? [],
            'query' => $request->get(),
            'body' => $request->post(),
        ]);
        return self::cut((string) json_encode($payload, JSON_UNESCAPED_UNICODE), self::TEXT_MAX);
    }

    // 原始请求 URL（含 query string），对齐 NestJS originalUrl
    private static function originalUrl(Request $request): string
    {
        $qs = $request->queryString();
        return $qs ? $request->path() . '?' . $qs : $request->path();
    }

    // 取请求 IP：XFF 原始值优先（不按逗号拆分，与 NestJS 一致），否则远端 IP，去掉 ::ffff: 前缀
    private static function getReqIP(Request $request): string
    {
        $xff = $request->header('x-forwarded-for');
        $ip = ($xff !== null && $xff !== '') ? $xff : $request->getRemoteIp();
        return str_replace('::ffff:', '', (string) $ip);
    }

    // 异常类短名（对齐 NestJS err.name，如 ApiException / Error）
    private static function shortClass(\Throwable $err): string
    {
        $name = get_class($err);
        $pos = strrchr($name, '\\');
        return $pos === false ? $name : substr($pos, 1);
    }

    // 按字符截断（多字节安全），避免中途截断破坏 UTF-8
    private static function cut(string $s, int $max): string
    {
        return mb_substr($s, 0, $max);
    }
}
