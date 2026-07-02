package com.qadmin.modules.system.notify

import com.qadmin.common.AjaxResult
import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
import com.qadmin.common.Log
import com.qadmin.common.RequiresPermissions
import com.qadmin.common.UserContext
import org.springframework.web.bind.annotation.DeleteMapping
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.ModelAttribute
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.PutMapping
import org.springframework.web.bind.annotation.RequestBody
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RestController

// 站内信控制器（对标 NestJS NotifyController）。前缀 /api-kotlin 由 WebConfig 自动加，这里写相对路径。
// 模板管理需 system:notify-template:* 权限；我的消息按当前登录用户，无显式权限。
@RestController
@RequestMapping("/system/notify")
class NotifyController(private val notifyService: NotifyService) {

    // ========== 模板管理 ==========

    // 分页查询模板
    @GetMapping("/template/list")
    @RequiresPermissions(["system:notify-template:query"])
    fun templateList(@ModelAttribute query: NotifyTemplateListDto): Any? {
        val (rows, total) = notifyService.templateList(query)
        return AjaxResult.page(rows, total)
    }

    // 模板详情
    @GetMapping("/template/{id}")
    @RequiresPermissions(["system:notify-template:query"])
    fun templateDetail(@PathVariable id: Int): Any? = DataObj.create(notifyService.findTemplateById(id))

    // 新增模板
    @PostMapping("/template")
    @RequiresPermissions(["system:notify-template:add"])
    @Log(title = "站内信模板", businessType = BusinessType.INSERT)
    fun addTemplate(@RequestBody template: NotifyTemplateEntity): Any? {
        notifyService.addTemplate(template)
        return com.qadmin.common.Ok.success()
    }

    // 编辑模板
    @PutMapping("/template")
    @RequiresPermissions(["system:notify-template:edit"])
    @Log(title = "站内信模板", businessType = BusinessType.UPDATE)
    fun updateTemplate(@RequestBody template: NotifyTemplateEntity): Any? {
        notifyService.updateTemplate(template)
        return com.qadmin.common.Ok.success()
    }

    // 删除模板
    @DeleteMapping("/template/{ids}")
    @RequiresPermissions(["system:notify-template:remove"])
    @Log(title = "站内信模板", businessType = BusinessType.DELETE)
    fun deleteTemplate(@PathVariable ids: String): Any? {
        notifyService.deleteTemplate(parseIds(ids))
        return com.qadmin.common.Ok.success()
    }

    // 按模板发送站内信（测试）
    @PostMapping("/send-test")
    @RequiresPermissions(["system:notify-template:edit"])
    @Log(title = "站内信发送测试", businessType = BusinessType.OTHER)
    fun sendTest(@RequestBody dto: SendNotifyDto): Any? {
        notifyService.send(dto.templateCode, dto.userId ?: throw com.qadmin.common.ApiException("接收用户编号不能为空"), dto.params)
        return com.qadmin.common.Ok.success()
    }

    // ========== 我的消息 ==========

    // 我的站内信分页
    @GetMapping("/message/my-list")
    fun myList(@ModelAttribute query: MyMessageListDto): Any? {
        val (rows, total) = notifyService.myList(UserContext.require().userId, query)
        return AjaxResult.page(rows, total)
    }

    // 未读数量
    @GetMapping("/message/unread-count")
    fun unreadCount(): Any? = DataObj.create(notifyService.unreadCount(UserContext.require().userId))

    // 标记已读
    @PutMapping("/message/read")
    fun read(@RequestBody dto: ReadDto): Any? {
        notifyService.markRead(UserContext.require().userId, dto.ids)
        return com.qadmin.common.Ok.success()
    }

    // 全部已读
    @PutMapping("/message/read-all")
    fun readAll(): Any? {
        notifyService.markAllRead(UserContext.require().userId)
        return com.qadmin.common.Ok.success()
    }

    // 删除我的消息
    @DeleteMapping("/message/{ids}")
    fun deleteMessage(@PathVariable ids: String): Any? {
        notifyService.deleteMessage(UserContext.require().userId, parseIds(ids))
        return com.qadmin.common.Ok.success()
    }

    // 逗号分隔 id 串 → Int 列表（过滤非正整数）
    private fun parseIds(raw: String): List<Int> =
        raw.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 }
}
