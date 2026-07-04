<?php

namespace app\modules\system\sms;

use app\common\Env;
use app\common\Logger;

// 短信发送器，逐行对齐 NestJS sms_sender.ts
// 内置渠道：debug（仅打印，开发用）/ http（通用 HTTP 网关）/ aliyun / tencent
// 扩展新渠道：在 create() 注册分支即可
//
// $channel 为 camelCase 数组（SmsService::channelToArray 构造）：
//   id, signature, code, apiUrl, apiKey, apiSecret, status
class SmsSender
{
    // 渠道分发：debug/http/aliyun/tencent，其余为不支持
    public static function create(string $code): self
    {
        return new self($code);
    }

    public function __construct(private readonly string $code)
    {
    }

    // 发送：返回 ['success'=>bool, 'error'=>?string]
    public function send(array $channel, string $mobile, string $content, string $apiTemplateId, array $params): array
    {
        return match ($this->code) {
            'http' => self::sendHttp($channel, $mobile, $content, $apiTemplateId, $params),
            'debug' => self::sendDebug($mobile, $content),
            'aliyun' => self::sendAliyun($channel, $mobile, $apiTemplateId, $params),
            'tencent' => self::sendTencent($channel, $mobile, $apiTemplateId, $params),
            default => ['success' => false, 'error' => "短信渠道[{$this->code}]暂未实现，请使用 debug/http/aliyun/tencent 或扩展 sms_sender"],
        };
    }

    // ========== debug：仅打印渲染后内容 ==========
    private static function sendDebug(string $mobile, string $content): array
    {
        if (Env::isDev()) {
            Logger::debug('sms', "-> $mobile: $content");
        }
        return ['success' => true];
    }

    // ========== http：通用网关，POST JSON，仅看 HTTP 状态码 ==========
    private static function sendHttp(array $channel, string $mobile, string $content, string $apiTemplateId, array $params): array
    {
        if (($channel['apiUrl'] ?? '') === '') {
            return ['success' => false, 'error' => 'http 渠道未配置网关地址'];
        }
        $body = json_encode([
            'mobile' => $mobile,
            'content' => $content,
            'signature' => $channel['signature'],
            'apiKey' => $channel['apiKey'],
            'apiTemplateId' => $apiTemplateId,
            'params' => $params,
        ], JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
        [$status] = self::loggedFetch('SMS', $channel['apiUrl'], 'POST', ['Content-Type: application/json'], $body);
        if ($status < 200 || $status >= 300) {
            return ['success' => false, 'error' => "网关返回 $status"];
        }
        return ['success' => true];
    }

    // ========== 阿里云 Dysmsapi V3（ACS3-HMAC-SHA256）==========
    // 渠道字段：apiKey=AccessKeyId，apiSecret=AccessKeySecret，signature=短信签名；模板 apiTemplateId=TemplateCode
    private static function sendAliyun(array $channel, string $mobile, string $apiTemplateId, array $params): array
    {
        $host = 'dysmsapi.aliyuncs.com';
        $version = '2017-05-25';
        if (($channel['apiKey'] ?? '') === '' || ($channel['apiSecret'] ?? '') === '') {
            return ['success' => false, 'error' => 'aliyun 渠道未配置 apiKey/apiSecret'];
        }
        if (($channel['signature'] ?? '') === '') {
            return ['success' => false, 'error' => 'aliyun 渠道未配置短信签名'];
        }

        // 1. 业务参数（key 升序），RPC 接口 query 拼 URL、body 为空
        $query = [
            'PhoneNumbers' => $mobile,
            'SignName' => $channel['signature'],
            'TemplateCode' => $apiTemplateId,
            'TemplateParam' => json_encode((object) $params, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES),
        ];
        $keys = array_keys($query);
        sort($keys);
        $canonicalQuery = implode('&', array_map(fn ($k) => self::percentCode($k) . '=' . self::percentCode($query[$k]), $keys));

        // 2. 空请求体哈希
        $hashedPayload = hash('sha256', '');

        // 3. 规范化请求头（host + x-acs-*）
        $date = gmdate('Y-m-d\TH:i:s\Z');
        $headers = [
            'host' => $host,
            'x-acs-version' => $version,
            'x-acs-action' => 'SendSms',
            'x-acs-date' => $date,
            'x-acs-signature-nonce' => self::uuidV4(),
            'x-acs-content-sha256' => $hashedPayload,
        ];
        $signKeys = array_keys($headers);
        sort($signKeys);
        $canonicalHeaders = '';
        foreach ($signKeys as $k) {
            $canonicalHeaders .= $k . ':' . trim($headers[$k]) . "\n";
        }
        $signedHeaders = implode(';', $signKeys);

        // 4. 计算 Authorization 签名
        $canonicalRequest = implode("\n", ['POST', '/', $canonicalQuery, $canonicalHeaders, $signedHeaders, $hashedPayload]);
        $stringToSign = "ACS3-HMAC-SHA256\n" . hash('sha256', $canonicalRequest);
        $signature = hash_hmac('sha256', $stringToSign, $channel['apiSecret']);
        $headers['Authorization'] = "ACS3-HMAC-SHA256 Credential={$channel['apiKey']}, SignedHeaders=$signedHeaders, Signature=$signature";

        // 5. 发起请求（query 在 URL、body 空）
        $url = "https://$host/?$canonicalQuery";
        [$status, $respBody] = self::loggedFetch('SMS-ALIYUN', $url, 'POST', self::toHeaderLines($headers), '');
        $data = json_decode($respBody, true);
        $data = is_array($data) ? $data : [];
        if (($data['Code'] ?? null) === 'OK') {
            return ['success' => true];
        }
        $code = $data['Code'] ?? $status;
        $msg = $data['Message'] ?? '阿里云短信发送失败';
        return ['success' => false, 'error' => "$code: $msg"];
    }

    // ========== 腾讯云 SMS v3（TC3-HMAC-SHA256）==========
    // 渠道字段：apiKey="secretId sdkAppId"（空格分隔），apiSecret=SecretKey，signature=SignName；模板 apiTemplateId=TemplateId
    private static function sendTencent(array $channel, string $mobile, string $apiTemplateId, array $params): array
    {
        $host = 'sms.tencentcloudapi.com';
        $version = '2021-01-11';
        $region = 'ap-guangzhou';
        $parts = preg_split('/\s+/', trim((string) ($channel['apiKey'] ?? '')), -1, PREG_SPLIT_NO_EMPTY);
        $secretId = $parts[0] ?? '';
        $sdkAppId = $parts[1] ?? '';
        if ($secretId === '' || $sdkAppId === '') {
            return ['success' => false, 'error' => 'tencent 渠道 apiKey 需配置为 "secretId sdkAppId"'];
        }
        if (($channel['apiSecret'] ?? '') === '') {
            return ['success' => false, 'error' => 'tencent 渠道未配置 apiSecret'];
        }

        // 1. 请求体（TemplateParamSet 按参数值顺序取并字符串化）
        $action = 'SendSms';
        $body = [
            'PhoneNumberSet' => [$mobile],
            'SmsSdkAppId' => $sdkAppId,
            'SignName' => $channel['signature'],
            'TemplateId' => $apiTemplateId,
            'TemplateParamSet' => array_values(array_map(fn ($v) => self::jsString($v), $params)),
        ];
        $bodyJson = json_encode($body, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);

        // 2. 规范化请求与签名
        $timestamp = time();
        $date = gmdate('Y-m-d', $timestamp);
        $canonicalHeaders = "content-type:application/json; charset=utf-8\nhost:$host\nx-tc-action:" . strtolower($action) . "\n";
        $signedHeaders = 'content-type;host;x-tc-action';
        $canonicalRequest = implode("\n", ['POST', '/', '', $canonicalHeaders, $signedHeaders, hash('sha256', $bodyJson)]);
        $credentialScope = "$date/sms/tc3_request";
        $stringToSign = "TC3-HMAC-SHA256\n$timestamp\n$credentialScope\n" . hash('sha256', $canonicalRequest);

        // 3. 派生签名密钥（HMAC 链，中间结果为二进制）
        $secretDate = hash_hmac('sha256', $date, 'TC3' . $channel['apiSecret'], true);
        $secretService = hash_hmac('sha256', 'sms', $secretDate, true);
        $secretSigning = hash_hmac('sha256', 'tc3_request', $secretService, true);
        $signature = hash_hmac('sha256', $stringToSign, $secretSigning);

        // 4. 发起请求
        $headers = [
            'Content-Type' => 'application/json; charset=utf-8',
            'Host' => $host,
            'X-TC-Action' => $action,
            'X-TC-Timestamp' => (string) $timestamp,
            'X-TC-Version' => $version,
            'X-TC-Region' => $region,
            'Authorization' => "TC3-HMAC-SHA256 Credential=$secretId/$credentialScope, SignedHeaders=$signedHeaders, Signature=$signature",
        ];
        [, $respBody] = self::loggedFetch('SMS-TENCENT', "https://$host", 'POST', self::toHeaderLines($headers), $bodyJson);
        $data = json_decode($respBody, true);
        $response = is_array($data) && isset($data['Response']) && is_array($data['Response']) ? $data['Response'] : [];
        if (isset($response['Error'])) {
            return ['success' => false, 'error' => "{$response['Error']['Code']}: {$response['Error']['Message']}"];
        }
        $sendStatus = $response['SendStatusSet'][0] ?? null;
        if ($sendStatus && ($sendStatus['Code'] ?? null) === 'Ok') {
            return ['success' => true];
        }
        if ($sendStatus) {
            return ['success' => false, 'error' => "{$sendStatus['Code']}: {$sendStatus['Message']}"];
        }
        return ['success' => false, 'error' => '腾讯云短信发送失败'];
    }

    // ========== 工具 ==========

    // 阿里云 RFC3986 percent 编码：PHP rawurlencode 已编码 ! ' ( ) * 空格，~ 保留，与 JS encodeURIComponent + 替换结果一致
    private static function percentCode(string $str): string
    {
        return rawurlencode($str);
    }

    // 模拟 JS String()：null->'null'、true/false->'true'/'false'、其余直接转字符串
    private static function jsString($v): string
    {
        if ($v === null) {
            return 'null';
        }
        if (is_bool($v)) {
            return $v ? 'true' : 'false';
        }
        return (string) $v;
    }

    // 关联头数组 -> curl 头行
    private static function toHeaderLines(array $headers): array
    {
        $lines = [];
        foreach ($headers as $k => $v) {
            $lines[] = "$k: $v";
        }
        return $lines;
    }

    // RFC4122 v4 UUID
    private static function uuidV4(): string
    {
        $b = random_bytes(16);
        $b[6] = chr((ord($b[6]) & 0x0f) | 0x40);
        $b[8] = chr((ord($b[8]) & 0x3f) | 0x80);
        return vsprintf('%s%s-%s-%s-%s-%s%s%s', str_split(bin2hex($b), 4));
    }

    // 出站 HTTP：对齐项目「禁止裸 client」规则，统一记录 请求/响应（dev 打印）；返回 [status, body]
    // SMS 为管理后台非热路径，curl 同步阻塞可接受
    private static function loggedFetch(string $label, string $url, string $method, array $headerLines, string $body): array
    {
        $start = microtime(true);
        $ch = curl_init();
        curl_setopt_array($ch, [
            CURLOPT_URL => $url,
            CURLOPT_CUSTOMREQUEST => $method,
            CURLOPT_HTTPHEADER => $headerLines,
            CURLOPT_POSTFIELDS => $body,
            CURLOPT_RETURNTRANSFER => true,
            CURLOPT_TIMEOUT => 15,
            CURLOPT_CONNECTTIMEOUT => 10,
        ]);
        $respBody = curl_exec($ch);
        $status = (int) curl_getinfo($ch, CURLINFO_HTTP_CODE);
        $curlErr = curl_error($ch);
        curl_close($ch);
        if ($respBody === false) {
            $respBody = '';
        }
        if (Env::isDev()) {
            $ms = (int) ((microtime(true) - $start) * 1000);
            Logger::debug($label, "$method $url -> $status (${ms}ms)" . ($curlErr ? " curlErr=$curlErr" : '') . " req=$body resp=$respBody");
        }
        // 网络层失败（status=0）按非 2xx 处理，body 为空 -> 上层 json_decode 得 []，走 provider 失败兜底
        return [$status, (string) $respBody];
    }
}
