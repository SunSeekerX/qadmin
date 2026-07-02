package com.qadmin.modules.system.sms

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

// 短信管理控制器（对标 NestJS SmsController）。前缀 /api-kotlin 由 WebConfig 自动加。
// 端点逐行对照前端 http_api.js 151-163 与 NestJS sms.controller.ts。
@RestController
@RequestMapping("/system/sms")
class SmsController(private val smsService: SmsService) {

    // ========== 渠道 ==========

    @GetMapping("/channel/list")
    @RequiresPermissions(["system:sms-channel:query"])
    fun channelList(@ModelAttribute query: SmsChannelListDto): Any? {
        val (rows, total) = smsService.channelList(query)
        return AjaxResult.page(rows, total)
    }

    @GetMapping("/channel/enabled-list")
    fun channelEnabledList(): Any? = smsService.channelEnabledList()

    @GetMapping("/channel/{id}")
    @RequiresPermissions(["system:sms-channel:query"])
    fun channelDetail(@PathVariable id: Int): Any? = DataObj.create(smsService.findChannelById(id))

    @PostMapping("/channel")
    @RequiresPermissions(["system:sms-channel:add"])
    @RepeatSubmit
    @Log(title = "短信渠道", businessType = BusinessType.INSERT)
    fun addChannel(@RequestBody channel: SmsChannelEntity): Any? {
        smsService.addChannel(channel)
        return com.qadmin.common.Ok.success()
    }

    @PutMapping("/channel")
    @RequiresPermissions(["system:sms-channel:edit"])
    @RepeatSubmit
    @Log(title = "短信渠道", businessType = BusinessType.UPDATE)
    fun updateChannel(@RequestBody channel: SmsChannelEntity): Any? {
        smsService.updateChannel(channel)
        return com.qadmin.common.Ok.success()
    }

    @DeleteMapping("/channel/{ids}")
    @RequiresPermissions(["system:sms-channel:remove"])
    @Log(title = "短信渠道", businessType = BusinessType.DELETE)
    fun deleteChannel(@PathVariable ids: String): Any? {
        smsService.deleteChannel(parseIds(ids))
        return com.qadmin.common.Ok.success()
    }

    // ========== 模板 ==========

    @GetMapping("/template/list")
    @RequiresPermissions(["system:sms-template:query"])
    fun templateList(@ModelAttribute query: SmsTemplateListDto): Any? {
        val (rows, total) = smsService.templateList(query)
        return AjaxResult.page(rows, total)
    }

    @GetMapping("/template/{id}")
    @RequiresPermissions(["system:sms-template:query"])
    fun templateDetail(@PathVariable id: Int): Any? = DataObj.create(smsService.findTemplateById(id))

    @PostMapping("/template")
    @RequiresPermissions(["system:sms-template:add"])
    @RepeatSubmit
    @Log(title = "短信模板", businessType = BusinessType.INSERT)
    fun addTemplate(@RequestBody template: SmsTemplateEntity): Any? {
        smsService.addTemplate(template)
        return com.qadmin.common.Ok.success()
    }

    @PutMapping("/template")
    @RequiresPermissions(["system:sms-template:edit"])
    @RepeatSubmit
    @Log(title = "短信模板", businessType = BusinessType.UPDATE)
    fun updateTemplate(@RequestBody template: SmsTemplateEntity): Any? {
        smsService.updateTemplate(template)
        return com.qadmin.common.Ok.success()
    }

    @DeleteMapping("/template/{ids}")
    @RequiresPermissions(["system:sms-template:remove"])
    @Log(title = "短信模板", businessType = BusinessType.DELETE)
    fun deleteTemplate(@PathVariable ids: String): Any? {
        smsService.deleteTemplate(parseIds(ids))
        return com.qadmin.common.Ok.success()
    }

    // ========== 日志 / 发送 ==========

    @GetMapping("/log/list")
    @RequiresPermissions(["system:sms-log:query"])
    fun logList(@ModelAttribute query: SmsLogListDto): Any? {
        val (rows, total) = smsService.logList(query)
        return AjaxResult.page(rows, total)
    }

    @PostMapping("/send-test")
    @RequiresPermissions(["system:sms-template:edit"])
    @Log(title = "短信发送测试", businessType = BusinessType.OTHER)
    fun sendTest(@RequestBody dto: SendSmsDto): Any? {
        val mobile = dto.mobile ?: throw com.qadmin.common.ApiException("手机号不能为空")
        val templateCode = dto.templateCode ?: throw com.qadmin.common.ApiException("模板编码不能为空")
        return DataObj.create(smsService.sendSms(mobile, templateCode, dto.params))
    }

    // 逗号分隔 id 串 → Int 列表（过滤非正整数）
    private fun parseIds(raw: String): List<Int> =
        raw.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 }
}
