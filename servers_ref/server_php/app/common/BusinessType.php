<?php

namespace app\common;

// 操作日志业务类型，对齐 NestJS BusinessTypeEnum
class BusinessType
{
    const OTHER = '1';
    const INSERT = '2';
    const UPDATE = '3';
    const DELETE = '4';
    const GRANT = '5';
    const EXPORT = '6';
    const IMPORT = '7';
    const FORCE = '8';
    const CLEAN = '9';
}
