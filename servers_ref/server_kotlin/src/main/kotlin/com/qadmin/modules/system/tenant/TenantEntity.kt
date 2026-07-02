package com.qadmin.modules.system.tenant

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.fasterxml.jackson.databind.annotation.JsonDeserialize
import com.qadmin.common.BaseEntity
import java.time.LocalDateTime

// 租户实体（对齐 NestJS Tenant）。自身不做行级隔离，仅平台超管可操作。
// 软删 del_flag '0'/'2' 由 MP 全局逻辑删除处理（deleteById 即软删）。tenant_id=0 为系统租户。
@TableName("sys_tenant")
class TenantEntity : BaseEntity() {
    @TableId(value = "tenant_id", type = IdType.AUTO)
    var tenantId: Int? = null
    var name: String? = null
    var contactName: String? = ""
    var contactMobile: String? = ""
    var website: String? = ""
    var contactUserId: Int? = null
    var status: String? = "0"
    var packageId: Int? = 0

    @JsonDeserialize(using = FlexibleDateTimeDeserializer::class)
    var expireTime: LocalDateTime? = null

    var accountCount: Int? = 0
    var delFlag: String? = "0"
}
