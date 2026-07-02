<?php

namespace app\common\attributes;

// 数据权限，对齐 NestJS @DataScope（dept/user 表别名）
#[\Attribute(\Attribute::TARGET_METHOD)]
class DataScope
{
    public function __construct(public string $deptAlias = 'dept', public string $userAlias = 'user')
    {
    }
}
