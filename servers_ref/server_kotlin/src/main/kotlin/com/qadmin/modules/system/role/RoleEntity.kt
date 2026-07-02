package com.qadmin.modules.system.role

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 角色实体。data_scope: 1全部 2自定义 3本部门 4本部门及以下 5仅本人。软删 del_flag '0'/'2'。
@TableName("sys_role")
class RoleEntity : BaseEntity() {
    @TableId(value = "role_id", type = IdType.AUTO)
    var roleId: Int? = null
    var roleName: String? = null
    var roleKey: String? = null
    var roleSort: Int? = 0
    var dataScope: String? = "1"
    var menuCheckStrictly: Int? = 1
    var deptCheckStrictly: Int? = 1
    var status: String? = "0"
    var delFlag: String? = "0"
    var tenantId: Int? = 0
}
