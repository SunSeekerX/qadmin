<?php

namespace app\common\attributes;

use app\common\Logical;

// 角色标识，对齐 NestJS @RequiresRoles
#[\Attribute(\Attribute::TARGET_METHOD)]
class RequiresRoles
{
    public array $roles;

    public function __construct(string|array $roles, public int $logical = Logical::OR)
    {
        $this->roles = (array) $roles;
    }
}
