package com.qadmin.modules.monitor;

import com.qadmin.common.AuthHolder;
import com.qadmin.common.Keep;
import com.qadmin.common.TenantContext;
import com.qadmin.common.anno.RequiresPermissions;
import jakarta.servlet.http.HttpServletResponse;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.RestController;
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter;

@RestController
public class WorkerStreamController {
  private final WorkerStreamService stream;
  public WorkerStreamController(WorkerStreamService stream) { this.stream = stream; }

  @Keep
  @GetMapping(value = "/monitor/dashboard/worker-stream", produces = "text/event-stream")
  @RequiresPermissions("monitor:resource:list")
  public SseEmitter workerStream(HttpServletResponse response) {
    response.setHeader("Cache-Control", "no-cache, no-transform");
    response.setHeader("X-Accel-Buffering", "no");
    return stream.open(AuthHolder.get().getToken(), TenantContext.getHeaderTenantId());
  }
}
