package com.qadmin.modules.monitor.worker

import com.qadmin.common.Keep
import com.qadmin.common.RequiresPermissions
import com.qadmin.common.UserContext
import jakarta.servlet.http.HttpServletResponse
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.RestController
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter

@RestController
class WorkerStreamController(private val stream: WorkerStreamService) {
    @Keep
    @GetMapping("/monitor/dashboard/worker-stream", produces = ["text/event-stream"])
    @RequiresPermissions(["monitor:resource:list"])
    fun workerStream(response: HttpServletResponse): SseEmitter {
        response.setHeader("Cache-Control", "no-cache, no-transform")
        response.setHeader("X-Accel-Buffering", "no")
        return stream.open(UserContext.require().token)
    }
}
