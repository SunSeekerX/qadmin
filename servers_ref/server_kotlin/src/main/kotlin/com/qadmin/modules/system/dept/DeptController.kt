package com.qadmin.modules.system.dept

import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
import com.qadmin.common.DataScope
import com.qadmin.common.Log
import com.qadmin.common.RepeatSubmit
import com.qadmin.common.RequiresPermissions
import org.springframework.web.bind.annotation.DeleteMapping
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.ModelAttribute
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.PutMapping
import org.springframework.web.bind.annotation.RequestBody
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RestController

// 部门管理控制器（对齐 routes.go 137-148、NestJS dept.controller.ts）。前缀 /api-kotlin 由 WebConfig 自动加。
@RestController
@RequestMapping("/system/dept")
class DeptController(private val deptService: DeptService) {

    // 部门列表 GET /system/dept/list
    @GetMapping("/list")
    @RequiresPermissions(["system:dept:query"])
    fun list(@ModelAttribute dto: DeptListDto): Any? = DataObj.create(deptService.list(dto))

    // 部门下拉树 GET /system/dept/treeselect（用户新增/编辑时也需要，允许多个权限之一）
    @GetMapping("/treeselect")
    @RequiresPermissions(["system:dept:query", "system:user:add", "system:user:edit"])
    @DataScope(deptAlias = "dept", userAlias = "user")
    fun treeselect(): Any? = DataObj.create(deptService.treeselect())

    // 排除自身及子树 GET /system/dept/list/exclude/{deptId}
    @GetMapping("/list/exclude/{deptId}")
    @RequiresPermissions(["system:dept:query"])
    fun listExclude(@PathVariable deptId: Int): Any? = DataObj.create(deptService.listExclude(deptId))

    // 角色部门权限树 GET /system/dept/roleDeptTreeselect/{roleId}（角色/部门管理均可访问）
    @GetMapping("/roleDeptTreeselect/{roleId}")
    @RequiresPermissions(["system:role:query", "system:dept:query"])
    fun roleDeptTreeselect(@PathVariable roleId: Int): Any? = DataObj.create(deptService.roleDeptTreeselect(roleId))

    // 部门详情 GET /system/dept/{deptId}
    @GetMapping("/{deptId}")
    @RequiresPermissions(["system:dept:query"])
    fun getById(@PathVariable deptId: Int): Any? = DataObj.create(deptService.getById(deptId))

    // 新增部门 POST /system/dept
    @PostMapping
    @RequiresPermissions(["system:dept:add"])
    @RepeatSubmit
    @Log(title = "部门管理", businessType = BusinessType.INSERT)
    fun create(@RequestBody dto: DeptSaveDto): Any? {
        deptService.create(dto)
        return com.qadmin.common.Ok.success()
    }

    // 编辑部门 PUT /system/dept
    @PutMapping
    @RequiresPermissions(["system:dept:edit"])
    @RepeatSubmit
    @Log(title = "部门管理", businessType = BusinessType.UPDATE)
    fun update(@RequestBody dto: DeptSaveDto): Any? {
        deptService.update(dto)
        return com.qadmin.common.Ok.success()
    }

    // 删除部门 DELETE /system/dept/{deptId}
    @DeleteMapping("/{deptId}")
    @RequiresPermissions(["system:dept:remove"])
    @Log(title = "部门管理", businessType = BusinessType.DELETE)
    fun delete(@PathVariable deptId: Int): Any? {
        deptService.delete(deptId)
        return com.qadmin.common.Ok.success()
    }
}
