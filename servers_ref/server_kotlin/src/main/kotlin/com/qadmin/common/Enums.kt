package com.qadmin.common

// 权限/角色组合逻辑（对齐 NestJS LogicalEnum）
enum class Logical { OR, AND }

// 操作日志业务类型（对齐 NestJS decorators.ts，char(1) 存储）
// 1其它 2新增 3修改 4删除 5授权 6导出 7导入 8强退 9清空
object BusinessType {
    const val OTHER = "1"
    const val INSERT = "2"
    const val UPDATE = "3"
    const val DELETE = "4"
    const val GRANT = "5"
    const val EXPORT = "6"
    const val IMPORT = "7"
    const val FORCE = "8"
    const val CLEAN = "9"
}
