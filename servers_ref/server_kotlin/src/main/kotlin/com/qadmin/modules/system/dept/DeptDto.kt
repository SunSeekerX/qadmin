package com.qadmin.modules.system.dept

// 部门查询参数（对齐 NestJS ReqDeptListDto / Go List 查询参数）。无分页：部门列表整树返回。
class DeptListDto {
    var deptName: String? = null
    var status: String? = null
}

// 部门新增/编辑请求体（对齐 NestJS ReqAddDeptDto/ReqUpdateDept、Go DeptHandler）。
// parentId 前端字段，映射到实体 parentDeptId；deptId 仅编辑时携带。
class DeptSaveDto {
    var deptId: Int? = null
    var parentId: Int? = 0
    var deptName: String? = null
    var orderNum: Int? = 0
    var leader: String? = null
    var phone: String? = null
    var email: String? = null
    var status: String? = "0"
}
