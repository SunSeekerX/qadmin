package com.qadmin.modules.system.notice

import com.qadmin.common.AjaxResult
import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
import com.qadmin.common.Log
import com.qadmin.common.RepeatSubmit
import com.qadmin.common.RequiresPermissions
import jakarta.validation.Valid
import org.springframework.web.bind.annotation.DeleteMapping
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.ModelAttribute
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.PutMapping
import org.springframework.web.bind.annotation.RequestBody
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RestController

// 通知公告控制器。前缀 /api-kotlin 由 WebConfig 自动加。
@RestController
@RequestMapping("/system/notice")
class NoticeController(private val noticeService: NoticeService) {

    // 分页查询公告列表
    @GetMapping("/list")
    @RequiresPermissions(["system:notice:query"])
    fun list(@ModelAttribute query: NoticeListDto): Any? {
        val (rows, total) = noticeService.list(query)
        return AjaxResult.page(rows, total)
    }

    // 通过 id 查询公告详情
    @GetMapping("/{noticeId}")
    @RequiresPermissions(["system:notice:query"])
    fun getById(@PathVariable noticeId: Int): Any? = DataObj.create(noticeService.findById(noticeId))

    // 新增公告
    @PostMapping
    @RequiresPermissions(["system:notice:add"])
    @RepeatSubmit
    @Log(title = "通知公告", businessType = BusinessType.INSERT)
    fun create(@RequestBody @Valid notice: NoticeEntity): Any? {
        noticeService.create(notice)
        return com.qadmin.common.Ok.success()
    }

    // 修改公告
    @PutMapping
    @RequiresPermissions(["system:notice:edit"])
    @RepeatSubmit
    @Log(title = "通知公告", businessType = BusinessType.UPDATE)
    fun update(@RequestBody @Valid notice: NoticeEntity): Any? {
        noticeService.update(notice)
        return com.qadmin.common.Ok.success()
    }

    // 批量删除公告（物理删除）
    @DeleteMapping("/{noticeIds}")
    @RequiresPermissions(["system:notice:remove"])
    @Log(title = "通知公告", businessType = BusinessType.DELETE)
    fun delete(@PathVariable noticeIds: String): Any? {
        noticeService.delete(parseIds(noticeIds))
        return com.qadmin.common.Ok.success()
    }

    // 逗号分隔 id 串 → Int 列表（过滤非正整数）
    private fun parseIds(raw: String): List<Int> =
        raw.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 }
}
