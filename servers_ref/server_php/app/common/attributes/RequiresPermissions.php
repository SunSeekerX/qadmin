<?php

namespace app\common\attributes;

use app\common\Logical;

// 操作权限，对齐 NestJS @RequiresPermissions
#[\Attribute(\Attribute::TARGET_METHOD)]
class RequiresPermissions
{
    public array $permissions;

    public function __construct(string|array $permissions, public int $logical = Logical::OR)
    {
        $this->permissions = (array) $permissions;
    }
}
