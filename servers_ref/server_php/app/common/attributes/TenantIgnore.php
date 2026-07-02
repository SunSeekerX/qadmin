<?php

namespace app\common\attributes;

// 忽略租户校验，对齐 NestJS @TenantIgnore
#[\Attribute(\Attribute::TARGET_METHOD | \Attribute::TARGET_CLASS)]
class TenantIgnore
{
}
