package com.qadmin.common

import com.baomidou.mybatisplus.annotation.FieldFill
import com.baomidou.mybatisplus.annotation.TableField
import java.time.LocalDateTime

// 公共审计列基类（对齐 NestJS BaseEntity）。时间由 MetaObjectHandler 在代码侧显式填充(UTC)，
// 不依赖 DB 默认值。无 version 列：NestJS base_entity 已移除乐观锁 version（人工决策 2026-06-21），init.sql 无此列。
// 日志表(oper_log/logininfor/job_log)从简，不继承本类。
open class BaseEntity {
    @TableField(value = "create_time", fill = FieldFill.INSERT)
    var createTime: LocalDateTime? = null

    @TableField(value = "update_time", fill = FieldFill.INSERT_UPDATE)
    var updateTime: LocalDateTime? = null

    @TableField(value = "create_by", fill = FieldFill.INSERT)
    var createBy: String? = null

    @TableField(value = "update_by", fill = FieldFill.INSERT_UPDATE)
    var updateBy: String? = null

    @TableField("remark")
    var remark: String? = null
}
