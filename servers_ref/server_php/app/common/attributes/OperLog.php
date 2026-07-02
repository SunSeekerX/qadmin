<?php

namespace app\common\attributes;

use app\common\BusinessType;

// 操作日志，对齐 NestJS @Log
#[\Attribute(\Attribute::TARGET_METHOD)]
class OperLog
{
    public function __construct(
        public string $title,
        public string $businessType = BusinessType::OTHER,
        public bool $saveRequest = true,
        public bool $saveResponse = true,
    ) {
    }
}
