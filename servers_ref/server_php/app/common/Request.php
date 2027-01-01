<?php

namespace app\common;

// 自定义请求类，挂载每请求上下文（鉴权后回填）
#[\AllowDynamicProperties]
class Request extends \support\Request
{
    public ?int $userId = null;
    public int $tenantId = 0;
    public array $adminSession;
    public ?string $dataScope = null;

    // 读取必填整数 POST 字段，非数字抛 400 参数校验失败
    public function requirePostInt(string $key = 'id'): int
    {
        $val = $this->post($key);
        if (!is_numeric($val)) {
            throw new ApiException('参数校验失败', 400);
        }
        return (int) $val;
    }
}
