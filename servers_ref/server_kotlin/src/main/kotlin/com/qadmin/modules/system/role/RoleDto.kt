package com.qadmin.modules.system.role

import com.qadmin.common.PageQuery
import jakarta.validation.constraints.Min
import jakarta.validation.constraints.NotBlank
import jakarta.validation.constraints.Size

// 角色分页查询参数（对齐 NestJS ReqRoleListDto / Go RoleListReq）
// 时间范围前端以 params[beginTime]/params[endTime] 传入，由控制器显式 @RequestParam 注入
class RoleListDto : PageQuery() {
    var roleName: String? = null
    var roleKey: String? = null
    var status: String? = null
    var beginTime: String? = null
    var endTime: String? = null
}

// 新增/编辑角色入参（对齐 Go Create/Update、NestJS ReqAddRoleDto/ReqUpdateRoleDto）
class RoleInput {
    // 更新时 roleId 必须为正整数（对齐 NestJS ReqUpdateRoleDto @Min(1)）：PUT roleId=0/负数 → 400，绝不落新增分支。
    // 新增(POST)不传 roleId（null），@Min 对 null 放行，不受影响；缺失的兜底在 update 控制器入口
    @field:Min(1, message = "角色ID必须为正整数")
    var roleId: Int? = null
    @field:Size(max = 30, message = "角色名称长度不能超过30个字符")
    var roleName: String? = null
    // roleKey 不可为空（对齐 NestJS role 实体 @IsNotEmpty）：空串/缺失 → 400，从入口挡掉，杜绝空串绕过唯一去重
    @field:NotBlank(message = "角色权限字符不能为空")
    var roleKey: String? = null
    var roleSort: Int? = 0
    var status: String? = "0"
    var menuCheckStrictly: Boolean? = true
    var deptCheckStrictly: Boolean? = true
    var menuIds: List<Int>? = null
    var remark: String? = null
}

// 分配数据权限入参（对齐 Go DataScope、NestJS ReqDataScopeDto）
class DataScopeInput {
    var roleId: Int? = null
    var dataScope: String? = null
    var deptIds: List<Int>? = null
    var deptCheckStrictly: Boolean? = false
}

// 修改角色状态入参
class ChangeStatusInput {
    var roleId: Int? = null
    var status: String? = null
}

// 单个取消用户角色授权入参（body）
class CancelAuthInput {
    var userId: Int? = null
    var roleId: Int? = null
}
