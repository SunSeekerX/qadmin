package com.qadmin.modules.biz.nav

import com.qadmin.common.ApiException
import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
import com.qadmin.common.Log
import com.qadmin.common.Public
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
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController

// 导航管理控制器（对标 NestJS NavController）。前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径。
// 列表接口前端读 res.data.rows / res.data.total（见 views/biz/nav），故用 DataObj.create(mapOf(rows,total))，
// 不用 AjaxResult.page（那会平铺到 res.rows，与本模块前端不符）。删除 body 兼容单 id 或 id 数组。
@RestController
@RequestMapping("/nav")
class NavController(private val navService: NavService) {

    // 前端导航页聚合数据（分类 + 其下网站）。对标 NestJS @Public。
    // 注意：真正免登需把 <prefix>/nav/data 加入 PublicPaths 白名单（见 issues）。
    @Public
    @GetMapping("/data")
    fun getNavData(): Any? = DataObj.create(navService.getFullNavData())

    // ========== 分类 ==========

    // 分页获取分类列表
    @GetMapping("/categories")
    @RequiresPermissions(["biz:nav:list"])
    fun getCategoriesPaging(@ModelAttribute query: NavCategoryListDto): Any? {
        val (rows, total) = navService.listCategories(query)
        return DataObj.create(mapOf("rows" to rows, "total" to total))
    }

    // 分类详情
    @GetMapping("/categories/{id}")
    @RequiresPermissions(["biz:nav:list"])
    fun getCategoryById(@PathVariable id: Int): Any? = DataObj.create(navService.getCategoryById(id))

    // 创建分类
    @PostMapping("/categories")
    @RequiresPermissions(["biz:nav:add"])
    @RepeatSubmit
    @Log(title = "导航管理", businessType = BusinessType.INSERT)
    fun createCategory(@RequestBody dto: CreateNavCategoryDto): Any? =
        DataObj.create(navService.createCategory(dto))

    // 更新分类
    @PutMapping("/categories/{id}")
    @RequiresPermissions(["biz:nav:edit"])
    @RepeatSubmit
    @Log(title = "导航管理", businessType = BusinessType.UPDATE)
    fun updateCategory(@PathVariable id: Int, @RequestBody dto: UpdateNavCategoryDto): Any? =
        DataObj.create(navService.updateCategory(id, dto))

    // 批量删除分类（body 为单 id 或 id 数组，物理删除并级联删其下网站）
    @DeleteMapping("/categories")
    @RequiresPermissions(["biz:nav:remove"])
    @Log(title = "导航管理", businessType = BusinessType.DELETE)
    fun bulkDeleteCategories(@RequestBody body: Any): Any? {
        navService.deleteCategoryByIds(parseIds(body))
        return DataObj.create(mapOf("success" to true))
    }

    // 删除单个分类（级联删其下网站）
    @DeleteMapping("/categories/{id}")
    @RequiresPermissions(["biz:nav:remove"])
    @Log(title = "导航管理", businessType = BusinessType.DELETE)
    fun deleteCategory(@PathVariable id: Int): Any? {
        navService.deleteCategory(id)
        return DataObj.create(mapOf("success" to true))
    }

    // ========== 网站 ==========

    // 全量网站列表（不分页，sort 升序，无权限要求，对标 NestJS GET /websites）
    @GetMapping("/websites")
    fun getWebsites(): Any? = DataObj.create(navService.getWebsites())

    // 网站详情
    @GetMapping("/websites/{id}")
    @RequiresPermissions(["biz:nav:list"])
    fun getWebsiteById(@PathVariable id: Int): Any? = DataObj.create(navService.getWebsiteById(id))

    // 分页获取分类下的网站列表
    @GetMapping("/categories/{categoryId}/websites/paging")
    @RequiresPermissions(["biz:nav:list"])
    fun getWebsitesByCategoryPaging(@PathVariable categoryId: Int, @ModelAttribute query: NavWebsiteListDto): Any? {
        val (rows, total) = navService.listWebsitesByCategory(categoryId, query)
        return DataObj.create(mapOf("rows" to rows, "total" to total))
    }

    // 分类下网站列表（不分页，sort 升序，对标 NestJS GET /categories/:categoryId/websites）
    @GetMapping("/categories/{categoryId}/websites")
    fun getWebsitesByCategory(@PathVariable categoryId: Int): Any? =
        DataObj.create(navService.getWebsitesByCategory(categoryId))

    // 创建网站
    @PostMapping("/websites")
    @RequiresPermissions(["biz:nav:add"])
    @RepeatSubmit
    @Log(title = "导航管理", businessType = BusinessType.INSERT)
    fun createWebsite(@RequestBody dto: CreateNavWebsiteDto): Any? =
        DataObj.create(navService.createWebsite(dto))

    // 更新网站
    @PutMapping("/websites/{id}")
    @RequiresPermissions(["biz:nav:edit"])
    @RepeatSubmit
    @Log(title = "导航管理", businessType = BusinessType.UPDATE)
    fun updateWebsite(@PathVariable id: Int, @RequestBody dto: UpdateNavWebsiteDto): Any? =
        DataObj.create(navService.updateWebsite(id, dto))

    // 批量删除网站（body 为单 id 或 id 数组，物理删除）
    @DeleteMapping("/websites")
    @RequiresPermissions(["biz:nav:remove"])
    @Log(title = "导航管理", businessType = BusinessType.DELETE)
    fun bulkDeleteWebsites(@RequestBody body: Any): Any? {
        navService.deleteWebsiteByIds(parseIds(body))
        return DataObj.create(mapOf("success" to true))
    }

    // 网站图标
    @GetMapping("/favicon")
    @RequiresPermissions(["biz:nav:list"])
    fun getFavicon(@RequestParam url: String): Any? = DataObj.create(navService.getFavicon(url))

    // 更新排序（type=categories|websites，对标 NestJS PUT /:type/:id/sort）
    @PutMapping("/{type}/{id}/sort")
    @RequiresPermissions(["biz:nav:edit"])
    @Log(title = "导航管理", businessType = BusinessType.UPDATE)
    fun updateSort(
        @PathVariable type: String,
        @PathVariable id: Int,
        @RequestBody body: Map<String, Any>,
    ): Any? {
        val sort = (body["sort"] as? Number)?.toInt() ?: throw ApiException("sort 不能为空")
        val entityType = if (type == "categories") "category" else "website"
        navService.updateSort(entityType, id, sort)
        return DataObj.create(mapOf("success" to true))
    }

    // 检查 URL 是否有效（SSRF 黑名单 + 5s 超时，无权限要求，对标 NestJS GET /check-url）
    @GetMapping("/check-url")
    fun checkUrl(@RequestParam url: String): Any? =
        DataObj.create(mapOf("success" to navService.checkUrl(url)))

    // body → Int 列表：兼容单个数字、数字数组、逗号分隔字符串（对齐前端 row.id||ids 与 NestJS ParseArrayPipe）
    private fun parseIds(body: Any?): List<Int> = when (body) {
        is Number -> listOf(body.toInt())
        is List<*> -> body.mapNotNull { (it as? Number)?.toInt() ?: it?.toString()?.trim()?.toIntOrNull() }.filter { it > 0 }
        is String -> body.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 }
        else -> emptyList()
    }
}
