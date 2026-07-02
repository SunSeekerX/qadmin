package com.qadmin.modules.system.user

import com.qadmin.common.PageQuery
import jakarta.validation.constraints.Max
import jakarta.validation.constraints.Min
import jakarta.validation.constraints.NotBlank
import jakarta.validation.constraints.Size

// 用户列表查询（对齐 NestJS ReqUserListDto / Go UserListReq）
// 时间范围前端发 params[beginTime]/params[endTime]，@ModelAttribute 按 BeanWrapper 桥接到 params map
class UserListQuery : PageQuery() {
    var userName: String? = null
    var phonenumber: String? = null
    var status: String? = null
    var deptId: Int? = null
    var params: MutableMap<String, String> = mutableMapOf()
}

// 新增/编辑用户入参（含 roleIds/postIds 关联；password 仅新增用）
class UserInput {
    var userId: Int? = null
    var userName: String? = null
    var nickName: String? = null
    var password: String? = null
    var email: String? = null
    var phonenumber: String? = null
    var sex: String? = null
    var avatar: String? = null
    var status: String? = null
    var deptId: Int? = null
    var tenantId: Int? = null
    var allowMultiSession: Int? = null
    var remark: String? = null
    var postIds: List<Int>? = null
    var roleIds: List<Int>? = null

    // 转实体：只搬业务字段，密码/盐/审计列在 service 控制；deptId 映射到列 dept_dept_id（实体属性同名 deptId）
    fun toEntity(): UserEntity {
        val e = UserEntity()
        e.userName = userName
        e.nickName = nickName
        e.email = email
        e.phonenumber = phonenumber
        e.sex = sex
        e.avatar = avatar
        e.status = status
        e.deptId = deptId
        e.tenantId = tenantId
        e.allowMultiSession = allowMultiSession
        e.remark = remark
        return e
    }
}

// 重置密码入参
class ResetPwdInput {
    var userId: Int? = null
    var password: String? = null
}

// 改状态入参
class ChangeStatusInput {
    var userId: Int? = null
    var status: String? = null
}

// 个人信息更新入参（仅安全字段）
class ProfileInput {
    var nickName: String? = null
    var email: String? = null
    var phonenumber: String? = null
    var sex: String? = null
}

// 分页偏好保存入参
class PaginationPrefInput {
    @field:NotBlank @field:Size(max = 100)
    var key: String? = null
    @field:Min(1) @field:Max(1000)
    var size: Int? = null
}
