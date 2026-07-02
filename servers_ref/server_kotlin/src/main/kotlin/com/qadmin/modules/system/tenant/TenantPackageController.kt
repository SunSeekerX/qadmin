package com.qadmin.modules.system.tenant

import com.qadmin.common.AjaxResult
import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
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

// 租户套餐管理控制器（对标 NestJS TenantPackageController）。
// 路由 /system/tenant-package，与前端 http_api 对齐。enabled-list 须在 /{id} 前声明。
@RestController
@RequestMapping("/system/tenant-package")
class TenantPackageController(private val packageService: TenantPackageService) {

    // 启用套餐列表（新增/编辑租户时下拉用，仅需登录态）
    @GetMapping("/enabled-list")
    fun enabledList(): Any? = DataObj.create(packageService.listEnabled())

    // 分页查询套餐列表
    @GetMapping("/list")
    @RequiresPermissions(["system:tenant:query"])
    fun list(@ModelAttribute query: TenantPackageListDto): Any? {
        val (rows, total) = packageService.list(query)
        return AjaxResult.page(rows, total)
    }

    // 通过 id 查询套餐详情
    @GetMapping("/{id}")
    @RequiresPermissions(["system:tenant:query"])
    fun getById(@PathVariable id: Int): Any? = DataObj.create(packageService.findById(id))

    // 新增套餐
    @PostMapping
    @RequiresPermissions(["system:tenant:add"])
    @RepeatSubmit
    @Log(title = "租户套餐", businessType = BusinessType.INSERT)
    fun create(@RequestBody pkg: TenantPackageEntity): Any? {
        packageService.create(pkg)
        return com.qadmin.common.Ok.success()
    }

    // 修改套餐
    @PutMapping
    @RequiresPermissions(["system:tenant:edit"])
    @RepeatSubmit
    @Log(title = "租户套餐", businessType = BusinessType.UPDATE)
    fun update(@RequestBody pkg: TenantPackageEntity): Any? {
        packageService.update(pkg)
        return com.qadmin.common.Ok.success()
    }

    // 批量删除套餐（软删 del_flag='2'；删除前校验无租户在用）
    @DeleteMapping("/{ids}")
    @RequiresPermissions(["system:tenant:remove"])
    @Log(title = "租户套餐", businessType = BusinessType.DELETE)
    fun delete(@PathVariable ids: String): Any? {
        packageService.delete(parseIds(ids))
        return com.qadmin.common.Ok.success()
    }

    // 逗号分隔 id 串 → Int 列表（过滤非正整数）
    private fun parseIds(raw: String): List<Int> =
        raw.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 }
}
