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
}
