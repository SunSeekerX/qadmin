package com.qadmin.modules.biz.isay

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
import org.springframework.web.bind.annotation.RestController

// 随言（微语）控制器（对标 NestJS IsayController）。前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径。
// 列表接口前端读 res.data.rows / res.data.total（见 views/biz/isay），故用 DataObj.create(mapOf(rows,total)) 包到 data，
// 不用 AjaxResult.page（那会平铺到 res.rows，与本模块前端不符）。增删改返回 null（原始 payload）。
@RestController
@RequestMapping("/isay")
class IsayController(private val isayService: IsayService) {

    // 新增随言（createBy/updateBy 由 MetaObjectHandler 取当前用户名填充）
    @PostMapping
    @RequiresPermissions(["biz:isay:add"])
    @RepeatSubmit
    @Log(title = "随言", businessType = BusinessType.INSERT)
    fun add(@RequestBody dto: CreateIsayDto): Any? {
        isayService.add(dto)
        return com.qadmin.common.Ok.success()
    }

    // 公开列表（免登录，status 强制 0，只返回 id/content/createTime）。
    // 真正免登已在 PublicPaths 白名单加入 <prefix>/isay/public。
    @Public
    @GetMapping("/public")
    fun publicList(@ModelAttribute query: IsayListDto): Any? {
        val (rows, total) = isayService.publicList(query)
        return DataObj.create(mapOf("rows" to rows, "total" to total))
    }

    // 后台分页列表
    @GetMapping("/list")
    @RequiresPermissions(["biz:isay:query"])
    fun list(@ModelAttribute query: IsayListDto): Any? {
        val (rows, total) = isayService.list(query)
        return DataObj.create(mapOf("rows" to rows, "total" to total))
    }

    // 详情
    @GetMapping("/{id}")
    @RequiresPermissions(["biz:isay:query"])
    fun one(@PathVariable id: Int): Any? = DataObj.create(isayService.findById(id))

    // 更新（只改 content/status）
    @PutMapping
    @RequiresPermissions(["biz:isay:edit"])
    @RepeatSubmit
    @Log(title = "随言", businessType = BusinessType.UPDATE)
    fun update(@RequestBody dto: UpdateIsayDto): Any? {
        isayService.update(dto)
        return com.qadmin.common.Ok.success()
    }

    // 批量删除（逗号分隔 ids → WHERE IN）
    @DeleteMapping("/{ids}")
    @RequiresPermissions(["biz:isay:remove"])
    @Log(title = "随言", businessType = BusinessType.DELETE)
    fun delete(@PathVariable ids: String): Any? {
        isayService.deleteByIds(ids.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 })
        return com.qadmin.common.Ok.success()
    }
}
