package com.qadmin.modules.system.mail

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

// 邮件管理控制器（对标 NestJS MailController）。account/template/log + 发送测试。
// 前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径。端点逐行对照 NestJS mail.controller.ts。
@RestController
@RequestMapping("/system/mail")
class MailController(private val mailService: MailService) {

    // ========== 账号 ==========

    // 分页查询账号
    @GetMapping("/account/list")
    @RequiresPermissions(["system:mail-account:query"])
    fun accountList(@ModelAttribute query: MailAccountListDto): Any? {
        val (rows, total) = mailService.accountList(query)
        return AjaxResult.page(rows, total)
    }

    // 启用账号列表（模板下拉）
    @GetMapping("/account/enabled-list")
    fun accountEnabledList(): Any? = DataObj.create(mailService.accountEnabledList())

    // 账号详情
    @GetMapping("/account/{id}")
    @RequiresPermissions(["system:mail-account:query"])
    fun accountDetail(@PathVariable id: Int): Any? = DataObj.create(mailService.findAccountById(id))

    // 新增账号
    @PostMapping("/account")
    @RequiresPermissions(["system:mail-account:add"])
    @RepeatSubmit
    @Log(title = "邮箱账号", businessType = BusinessType.INSERT)
    fun addAccount(@RequestBody account: MailAccountEntity): Any? {
        mailService.addAccount(account)
        return com.qadmin.common.Ok.success()
    }

    // 编辑账号
    @PutMapping("/account")
    @RequiresPermissions(["system:mail-account:edit"])
    @RepeatSubmit
    @Log(title = "邮箱账号", businessType = BusinessType.UPDATE)
    fun updateAccount(@RequestBody account: MailAccountEntity): Any? {
        mailService.updateAccount(account)
        return com.qadmin.common.Ok.success()
    }

    // 批量删除账号（物理删除）
    @DeleteMapping("/account/{ids}")
    @RequiresPermissions(["system:mail-account:remove"])
    @Log(title = "邮箱账号", businessType = BusinessType.DELETE)
    fun deleteAccount(@PathVariable ids: String): Any? {
        mailService.deleteAccount(parseIds(ids))
        return com.qadmin.common.Ok.success()
    }

    // ========== 模板 ==========

    // 分页查询模板
    @GetMapping("/template/list")
    @RequiresPermissions(["system:mail-template:query"])
    fun templateList(@ModelAttribute query: MailTemplateListDto): Any? {
        val (rows, total) = mailService.templateList(query)
        return AjaxResult.page(rows, total)
    }

    // 模板详情
    @GetMapping("/template/{id}")
    @RequiresPermissions(["system:mail-template:query"])
    fun templateDetail(@PathVariable id: Int): Any? = DataObj.create(mailService.findTemplateById(id))

    // 新增模板
    @PostMapping("/template")
    @RequiresPermissions(["system:mail-template:add"])
    @RepeatSubmit
    @Log(title = "邮件模板", businessType = BusinessType.INSERT)
    fun addTemplate(@RequestBody template: MailTemplateEntity): Any? {
        mailService.addTemplate(template)
        return com.qadmin.common.Ok.success()
    }

    // 编辑模板
    @PutMapping("/template")
    @RequiresPermissions(["system:mail-template:edit"])
    @RepeatSubmit
    @Log(title = "邮件模板", businessType = BusinessType.UPDATE)
    fun updateTemplate(@RequestBody template: MailTemplateEntity): Any? {
        mailService.updateTemplate(template)
        return com.qadmin.common.Ok.success()
    }

    // 批量删除模板（物理删除）
    @DeleteMapping("/template/{ids}")
    @RequiresPermissions(["system:mail-template:remove"])
    @Log(title = "邮件模板", businessType = BusinessType.DELETE)
    fun deleteTemplate(@PathVariable ids: String): Any? {
        mailService.deleteTemplate(parseIds(ids))
        return com.qadmin.common.Ok.success()
    }

    // ========== 日志 / 发送 ==========

    // 分页查询发送日志
    @GetMapping("/log/list")
    @RequiresPermissions(["system:mail-log:query"])
    fun logList(@ModelAttribute query: MailLogListDto): Any? {
        val (rows, total) = mailService.logList(query)
        return AjaxResult.page(rows, total)
    }

    // 发送测试邮件
    @PostMapping("/send-test")
    @RequiresPermissions(["system:mail-template:edit"])
    @RepeatSubmit
    @Log(title = "邮件发送测试", businessType = BusinessType.OTHER)
    fun sendTest(@RequestBody dto: SendMailDto): Any? {
        val to = dto.to ?: throw com.qadmin.common.ApiException("收件邮箱不能为空")
        val templateCode = dto.templateCode ?: throw com.qadmin.common.ApiException("模板编码不能为空")
        return DataObj.create(mailService.send(to, templateCode, dto.params))
    }

    // 逗号分隔 id 串 → Int 列表（过滤非正整数）
    private fun parseIds(raw: String): List<Int> =
        raw.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 }
}
