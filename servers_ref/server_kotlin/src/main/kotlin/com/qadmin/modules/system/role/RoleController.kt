package com.qadmin.modules.system.role

import com.qadmin.common.AjaxResult
import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
import com.qadmin.common.Keep
import com.qadmin.common.Log
import com.qadmin.common.RepeatSubmit
import com.qadmin.common.RequiresPermissions
import jakarta.servlet.http.HttpServletResponse
import jakarta.validation.Valid
import org.apache.poi.ss.usermodel.Workbook
import org.apache.poi.xssf.usermodel.XSSFWorkbook
import org.springframework.web.bind.annotation.DeleteMapping
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.ModelAttribute
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.PutMapping
import org.springframework.web.bind.annotation.RequestBody
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController
import java.net.URLEncoder
import java.nio.charset.StandardCharsets

// 角色管理控制器（对标 Go RoleHandler、NestJS RoleController）
// 前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径。端点清单逐行对照 routes.go 106-122。
@RestController
@RequestMapping("/system/role")
class RoleController(
    private val roleService: RoleService,
) {

    // 分页查询角色列表
    @GetMapping("/list")
    @RequiresPermissions(["system:role:query"])
    fun list(
        @ModelAttribute query: RoleListDto,
        @RequestParam(name = "params[beginTime]", required = false) beginTime: String?,
        @RequestParam(name = "params[endTime]", required = false) endTime: String?,
    ): Any? {
        query.beginTime = beginTime
        query.endTime = endTime
        val (rows, total) = roleService.list(query)
        return AjaxResult.page(rows, total)
    }

    // 部门权限树 + 该角色已勾选 deptId（role 分组下委托 dept，返回 {depts, checkedKeys}）
    @GetMapping("/deptTree/{roleId}")
    @RequiresPermissions(["system:role:query"])
    fun deptTree(@PathVariable roleId: Int): Any? = roleService.deptTreeByRole(roleId)

    // 分配数据权限
    @PutMapping("/dataScope")
    @RequiresPermissions(["system:role:edit"])
    @RepeatSubmit
    @Log(title = "角色管理", businessType = BusinessType.GRANT)
    fun dataScope(@RequestBody input: DataScopeInput): Any? {
        val roleId = input.roleId ?: throw com.qadmin.common.ApiException("角色ID不能为空")
        roleService.updateDataScope(roleId, input.dataScope, input.deptIds, input.deptCheckStrictly == true)
        return com.qadmin.common.Ok.success()
    }

    // 修改角色状态
    @PutMapping("/changeStatus")
    @RequiresPermissions(["system:role:edit"])
    @RepeatSubmit
    @Log(title = "角色管理", businessType = BusinessType.UPDATE)
    fun changeStatus(@RequestBody input: ChangeStatusInput): Any? {
        val roleId = input.roleId ?: throw com.qadmin.common.ApiException("角色ID不能为空")
        roleService.changeStatus(roleId, input.status ?: "0")
        return com.qadmin.common.Ok.success()
    }

    // 角色下已分配用户分页列表
    @GetMapping("/authUser/allocatedList")
    @RequiresPermissions(["system:role:query"])
    fun allocatedList(
        @RequestParam roleId: Int,
        @RequestParam(required = false) userName: String?,
        @RequestParam(required = false) phonenumber: String?,
        @RequestParam(defaultValue = "1") pageNum: Long,
        @RequestParam(defaultValue = "10") pageSize: Long,
    ): Any? {
        val (rows, total) = roleService.allocatedUserList(roleId, userName, phonenumber, pageNum, pageSize)
        return AjaxResult.page(rows, total)
    }

    // 角色下未分配用户分页列表
    @GetMapping("/authUser/unallocatedList")
    @RequiresPermissions(["system:role:query"])
    fun unallocatedList(
        @RequestParam roleId: Int,
        @RequestParam(required = false) userName: String?,
        @RequestParam(required = false) phonenumber: String?,
        @RequestParam(defaultValue = "1") pageNum: Long,
        @RequestParam(defaultValue = "10") pageSize: Long,
    ): Any? {
        val (rows, total) = roleService.unallocatedUserList(roleId, userName, phonenumber, pageNum, pageSize)
        return AjaxResult.page(rows, total)
    }

    // 单个取消用户角色授权（body: {userId, roleId}）
    @PutMapping("/authUser/cancel")
    @RequiresPermissions(["system:role:edit"])
    @RepeatSubmit
    @Log(title = "角色管理", businessType = BusinessType.GRANT)
    fun cancelAuthUser(@RequestBody input: CancelAuthInput): Any? {
        val roleId = input.roleId ?: throw com.qadmin.common.ApiException("角色ID不能为空")
        val userId = input.userId ?: throw com.qadmin.common.ApiException("用户ID不能为空")
        roleService.cancelAuthUser(roleId, listOf(userId))
        return com.qadmin.common.Ok.success()
    }

    // 批量取消用户角色授权（query: roleId, userIds 逗号串）
    @PutMapping("/authUser/cancelAll")
    @RequiresPermissions(["system:role:edit"])
    @RepeatSubmit
    @Log(title = "角色管理", businessType = BusinessType.GRANT)
    fun cancelAllAuthUser(@RequestParam roleId: Int, @RequestParam userIds: String): Any? {
        roleService.cancelAuthUser(roleId, parseIds(userIds))
        return com.qadmin.common.Ok.success()
    }

    // 给角色批量分配用户（query: roleId, userIds 逗号串）
    @PutMapping("/authUser/selectAll")
    @RequiresPermissions(["system:role:edit"])
    @RepeatSubmit
    @Log(title = "角色管理", businessType = BusinessType.GRANT)
    fun selectAllAuthUser(@RequestParam roleId: Int, @RequestParam userIds: String): Any? {
        roleService.selectAllAuthUser(roleId, parseIds(userIds))
        return com.qadmin.common.Ok.success()
    }

    // 导出角色列表
    @PostMapping("/export")
    @RequiresPermissions(["system:role:export"])
    @RepeatSubmit
    @Log(title = "角色管理", businessType = BusinessType.EXPORT)
    @Keep
    fun export(
        @ModelAttribute query: RoleListDto,
        @RequestParam(name = "params[beginTime]", required = false) beginTime: String?,
        @RequestParam(name = "params[endTime]", required = false) endTime: String?,
        response: HttpServletResponse,
    ) {
        query.beginTime = beginTime
        query.endTime = endTime
        val rows = roleService.listForExport(query)
        val headers = listOf("角色ID", "角色名称", "角色权限字符串", "显示顺序", "角色状态")
        val data = rows.map {
            listOf(
                it.roleId?.toString() ?: "",
                it.roleName ?: "",
                it.roleKey ?: "",
                it.roleSort?.toString() ?: "",
                it.status ?: "",
            )
        }
        writeExcel(response, "role.xlsx", headers, data)
    }

    // 通过 id 查询角色详情
    @GetMapping("/{roleId}")
    @RequiresPermissions(["system:role:query"])
    fun getById(@PathVariable roleId: Int): Any? = DataObj.create(roleService.findById(roleId))

    // 新增角色
    @PostMapping
    @RequiresPermissions(["system:role:add"])
    @RepeatSubmit
    @Log(title = "角色管理", businessType = BusinessType.INSERT)
    fun create(@RequestBody @Valid input: RoleInput): Any? {
        roleService.create(toEntity(input), input.menuIds)
        return com.qadmin.common.Ok.success()
    }

    // 编辑角色
    @PutMapping
    @RequiresPermissions(["system:role:edit"])
    @RepeatSubmit
    @Log(title = "角色管理", businessType = BusinessType.UPDATE)
    fun update(@RequestBody @Valid input: RoleInput): Any? {
        // roleId<=0 由 @Min(1) 挡为 400；此处兜底缺失(null)，同样以 400 VALIDATION_FAILED 拒绝，绝不落新增
        if (input.roleId == null) throw com.qadmin.common.ApiException("角色ID必须为正整数", 400, "VALIDATION_FAILED")
        roleService.update(toEntity(input), input.menuIds)
        return com.qadmin.common.Ok.success()
    }

    // 批量删除角色（软删）
    @DeleteMapping("/{roleIds}")
    @RequiresPermissions(["system:role:remove"])
    @Log(title = "角色管理", businessType = BusinessType.DELETE)
    fun delete(@PathVariable roleIds: String): Any? {
        roleService.delete(parseIds(roleIds))
        return com.qadmin.common.Ok.success()
    }

    // 入参 → 实体（Boolean 的 menuCheckStrictly/deptCheckStrictly 转 Int 0/1，对齐 Go 落库语义）
    private fun toEntity(input: RoleInput): RoleEntity = RoleEntity().apply {
        roleId = input.roleId
        roleName = input.roleName
        roleKey = input.roleKey
        roleSort = input.roleSort
        status = input.status
        menuCheckStrictly = if (input.menuCheckStrictly == false) 0 else 1
        deptCheckStrictly = if (input.deptCheckStrictly == false) 0 else 1
        remark = input.remark
    }

    // 逗号分隔 id 串 → Int 列表（过滤非正整数）
    private fun parseIds(raw: String): List<Int> =
        raw.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 }

    // 简单 POI 导出：表头 + 行数据 → xlsx 写入响应流
    private fun writeExcel(response: HttpServletResponse, fileName: String, headers: List<String>, rows: List<List<String>>) {
        response.contentType = "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"
        val encoded = URLEncoder.encode(fileName, StandardCharsets.UTF_8).replace("+", "%20")
        response.setHeader("Content-Disposition", "attachment; filename=\"$fileName\"; filename*=UTF-8''$encoded")
        val workbook: Workbook = XSSFWorkbook()
        try {
            val sheet = workbook.createSheet("Sheet1")
            val headerRow = sheet.createRow(0)
            headers.forEachIndexed { i, h -> headerRow.createCell(i).setCellValue(h) }
            rows.forEachIndexed { r, row ->
                val excelRow = sheet.createRow(r + 1)
                row.forEachIndexed { c, value -> excelRow.createCell(c).setCellValue(value) }
            }
            workbook.write(response.outputStream)
            response.outputStream.flush()
        } finally {
            workbook.close()
        }
    }
}
