<?php

namespace app\common\attributes;

// 标记无需 JWT 校验，对齐 NestJS @Public
#[\Attribute(\Attribute::TARGET_METHOD)]
class PublicRoute
{
}
