package com.qadmin.modules.monitor.online

import com.qadmin.common.AjaxResult
import com.qadmin.common.BusinessType
import com.qadmin.common.Log
import com.qadmin.common.RequiresPermissions
import org.springframework.web.bind.annotation.DeleteMapping
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController

// 在线用户控制器（对齐 routes.go monitor/online 段、NestJS online.controller.ts）
@RestController
@RequestMapping("/monitor/online")
class OnlineController(
    private val onlineService: OnlineService,
) {

    // 查询在线用户 GET /monitor/online/list
    @GetMapping("/list")
    @RequiresPermissions(["monitor:online:query"])
    fun list(
        @RequestParam(required = false, defaultValue = "") ipaddr: String,
        @RequestParam(required = false, defaultValue = "") userName: String,
    ): Any? {
        val (rows, total) = onlineService.list(ipaddr, userName)
        return AjaxResult.page(rows, total)
    }

    // 强退 DELETE /monitor/online/{tokenKey}（tokenKey 即在线 key）
    @DeleteMapping("/{tokenKey}")
    @RequiresPermissions(["monitor:online:forceLogout"])
    @Log(title = "强退用户", businessType = BusinessType.FORCE)
    fun forceLogout(@PathVariable tokenKey: String): Any? {
        onlineService.forceLogout(tokenKey)
        return com.qadmin.common.Ok.success()
    }
}
