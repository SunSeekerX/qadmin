package com.qadmin.modules.system.sensitiveword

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

// 敏感词管理控制器（对标 NestJS SensitiveWordController）。
// 前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径。路由路径逐行对照 NestJS controller。
// 权限点用连字符：system:sensitive-word:query/add/edit/remove。
@RestController
@RequestMapping("/system/sensitive-word")
class SensitiveWordController(private val sensitiveWordService: SensitiveWordService) {

    // 分页查询敏感词列表
    @GetMapping("/list")
    @RequiresPermissions(["system:sensitive-word:query"])
    fun list(@ModelAttribute query: SensitiveWordListDto): Any? {
        val (rows, total) = sensitiveWordService.list(query)
        return AjaxResult.page(rows, total)
    }

    // 检测文本是否含敏感词（仅登录即可，无独立权限点，对齐 NestJS）。
    // 放在 /{id} 之前声明，避免 "test" 被当作 id 匹配。
    @PostMapping("/test")
    fun test(@RequestBody dto: SensitiveTestDto): Any? {
        val words = sensitiveWordService.validate(dto.text)
        return DataObj.create(
            mapOf(
                "valid" to words.isEmpty(),
                "words" to words,
                "replaced" to sensitiveWordService.replace(dto.text),
            ),
        )
    }

    // 通过 id 查询敏感词详情
    @GetMapping("/{id}")
    @RequiresPermissions(["system:sensitive-word:query"])
    fun getById(@PathVariable id: Int): Any? = DataObj.create(sensitiveWordService.findById(id))

    // 新增敏感词
    @PostMapping
    @RequiresPermissions(["system:sensitive-word:add"])
    @RepeatSubmit
    @Log(title = "敏感词", businessType = BusinessType.INSERT)
    fun create(@RequestBody @Valid entity: SensitiveWordEntity): Any? {
        sensitiveWordService.create(entity)
        return com.qadmin.common.Ok.success()
    }

    // 编辑敏感词
    @PutMapping
    @RequiresPermissions(["system:sensitive-word:edit"])
    @RepeatSubmit
    @Log(title = "敏感词", businessType = BusinessType.UPDATE)
    fun update(@RequestBody @Valid entity: SensitiveWordEntity): Any? {
        sensitiveWordService.update(entity)
        return com.qadmin.common.Ok.success()
    }

    // 批量删除敏感词（物理删除，逗号分隔 id 串）
    @DeleteMapping("/{ids}")
    @RequiresPermissions(["system:sensitive-word:remove"])
    @Log(title = "敏感词", businessType = BusinessType.DELETE)
    fun delete(@PathVariable ids: String): Any? {
        sensitiveWordService.delete(parseIds(ids))
        return com.qadmin.common.Ok.success()
    }

    // 逗号分隔 id 串 → Int 列表（过滤非正整数）
    private fun parseIds(raw: String): List<Int> =
        raw.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 }
}
