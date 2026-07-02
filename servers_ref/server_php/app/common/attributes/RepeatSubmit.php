<?php

namespace app\common\attributes;

// 防重复提交，对齐 NestJS @RepeatSubmit（默认 5 秒）
#[\Attribute(\Attribute::TARGET_METHOD)]
class RepeatSubmit
{
    public function __construct(public int $interval = 5, public string $message = '请求过于频繁')
    {
    }
}
