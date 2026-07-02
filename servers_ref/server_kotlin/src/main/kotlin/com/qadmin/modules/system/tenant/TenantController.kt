package com.qadmin.modules.system.tenant

import com.qadmin.common.AjaxResult
import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
import com.qadmin.common.Log
import com.qadmin.common.Public
import com.qadmin.common.RepeatSubmit
import com.qadmin.common.RequiresPermissions
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.DeleteMapping
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.ModelAttribute
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.PutMapping
import org.springframework.web.bind.annotation.RequestBody
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RestController

// 租户管理控制器（对标 NestJS TenantController 的管理 CRUD）。
// 前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径。系统租户(tenant_id=0)禁改禁删。
@RestController
@RequestMapping("/system/tenant")
class TenantController(private val tenantService: TenantService) {

    // 启用租户列表，登录前下拉用，公开
    @Public
    @GetMapping("/simple-list")
    fun simpleList(): Any? = DataObj.create(tenantService.getSimpleList())

    // 按域名取启用租户编号，登录页自动定位，公开（须在 :id 路由前声明）
    @Public
    @GetMapping("/get-id-by-website")
    fun getIdByWebsite(@RequestParam website: String?): Any? =
        DataObj.create(tenantService.getTenantIdByWebsite(website))

    // 按租户名取启用租户编号，公开（须在 :id 路由前声明）
    @Public
    @GetMapping("/get-id-by-name")
    fun getIdByName(@RequestParam name: String?): Any? =
        DataObj.create(tenantService.getTenantIdByName(name))

    // 租户自助注册，公开（图形验证码 + 严格限流防滥用）
    @Public
    @PostMapping("/register")
    fun register(@RequestBody dto: TenantRegisterDto): Any? {
        tenantService.registerTenant(dto)
        return com.qadmin.common.Ok.success()
    }

    // 分页查询租户列表
    @GetMapping("/list")
    @RequiresPermissions(["system:tenant:query"])
    fun list(@ModelAttribute query: TenantListDto): Any? {
        val (rows, total) = tenantService.list(query)
        return AjaxResult.page(rows, total)
    }

    // 通过 id 查询租户详情
    @GetMapping("/{id}")
    @RequiresPermissions(["system:tenant:query"])
    fun getById(@PathVariable id: Int): Any? = DataObj.create(tenantService.findById(id))

    // 新增租户
    @PostMapping
    @RequiresPermissions(["system:tenant:add"])
    @RepeatSubmit
    @Log(title = "租户管理", businessType = BusinessType.INSERT)
    fun create(@RequestBody tenant: TenantEntity): Any? {
        tenantService.create(tenant)
        return com.qadmin.common.Ok.success()
    }

    // 修改租户
    @PutMapping
    @RequiresPermissions(["system:tenant:edit"])
    @RepeatSubmit
    @Log(title = "租户管理", businessType = BusinessType.UPDATE)
    fun update(@RequestBody tenant: TenantEntity): Any? {
        tenantService.update(tenant)
        return com.qadmin.common.Ok.success()
    }

    // 批量删除租户（软删 del_flag='2'）
    @DeleteMapping("/{ids}")
    @RequiresPermissions(["system:tenant:remove"])
    @Log(title = "租户管理", businessType = BusinessType.DELETE)
    fun delete(@PathVariable ids: String): Any? {
        tenantService.delete(parseIds(ids))
        return com.qadmin.common.Ok.success()
    }

    // 逗号分隔 id 串 → Int 列表（过滤非正整数；系统租户 0 由 service 拒绝）
    private fun parseIds(raw: String): List<Int> =
        raw.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it >= 0 }
}
