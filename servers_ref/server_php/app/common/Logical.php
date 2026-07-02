<?php

namespace app\common;

// 权限/角色校验逻辑，对齐 NestJS LogicalEnum
class Logical
{
    const OR = 0;  // 具备任意一个
    const AND = 1; // 同时具备所有
}
