<?php

namespace app\common;

// 日志脱敏：按字段名 denylist 递归打码请求参数，防密码/第三方密钥写入操作日志、API 访问/错误日志
// 逐字对齐 NestJS server/src/common/log_scrub.ts（denylist 模式 + 命中即整值替换 ***）
class LogScrub
{
    // 命中即认为敏感：密码/密钥/令牌/盐/凭据等（对齐 NestJS SENSITIVE_FIELD_PATTERN）
    private const SENSITIVE_FIELD_PATTERN = '/pass|pwd|secret|token|apikey|accesskey|secretkey|privatekey|salt|credential|authorization/i';

    private const SCRUB_MASK = '***';

    // 递归打码：命中 denylist 的字段整值替换为掩码；返回新值，不改原始数据
    public static function scrub($data)
    {
        if (!is_array($data)) {
            return $data;
        }
        $result = [];
        foreach ($data as $key => $value) {
            if (is_string($key) && preg_match(self::SENSITIVE_FIELD_PATTERN, $key)) {
                $result[$key] = self::SCRUB_MASK;
            } else {
                $result[$key] = self::scrub($value);
            }
        }
        return $result;
    }
}
