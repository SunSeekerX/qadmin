package com.qadmin.modules.system.user

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity
import java.time.LocalDateTime

// 用户实体。表名 sys_user，跟随原 user 表的反引号写法；密码/盐默认不查询(对齐 TypeORM select:false)。
@TableName("`sys_user`")
class UserEntity : BaseEntity() {
    @TableId(value = "user_id", type = IdType.AUTO)
    var userId: Int? = null
    var userName: String? = null
    var nickName: String? = null
    var userType: String? = "00"
    var email: String? = null
    var phonenumber: String? = null
    var sex: String? = "0"
    var avatar: String? = ""

    @TableField(value = "password", select = false)
    var password: String? = null

    @TableField(value = "salt", select = false)
    var salt: String? = null

    var status: String? = "0"
    var delFlag: String? = "0"
    var loginIp: String? = ""
    var loginDate: LocalDateTime? = null

    // 部门外键列（共享库 sys_user.dept_dept_id）
    @TableField("dept_dept_id")
    var deptId: Int? = null

    var allowMultiSession: Int? = 0
    var tenantId: Int? = 0
}
