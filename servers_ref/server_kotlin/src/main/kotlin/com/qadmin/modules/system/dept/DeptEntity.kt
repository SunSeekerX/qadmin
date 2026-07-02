package com.qadmin.modules.system.dept

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 部门实体（树形，mpath 物化路径）。软删 del_flag '0'/'2'。
@TableName("sys_dept")
class DeptEntity : BaseEntity() {
    @TableId(value = "dept_id", type = IdType.AUTO)
    var deptId: Int? = null
    var deptName: String? = ""
    var orderNum: Int? = 0
    var leader: String? = null
    var phone: String? = null
    var email: String? = null
    var status: String? = "0"
    var delFlag: String? = "0"
    var mpath: String? = ""

    @TableField("parent_dept_id")
    var parentDeptId: Int? = null

    var tenantId: Int? = 0
}
