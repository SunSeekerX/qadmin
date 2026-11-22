package com.qadmin.modules.monitor.frontend;
import com.fasterxml.jackson.databind.JsonNode;
import com.qadmin.common.*;
import com.qadmin.common.anno.RequiresPermissions;
import java.util.Map;
import org.springframework.web.bind.annotation.*;

@RestController @RequestMapping("/monitor/frontend")
public class FrontendController {
  private final FrontendService service;
  public FrontendController(FrontendService service){this.service=service;}
  private void platform(){var u=AuthHolder.get();if(u==null||u.getTenantId()==null||u.getTenantId()!=0)throw new ApiException("仅平台管理员可访问",403);}
  @GetMapping("/config") @RequiresPermissions("monitor:frontend:list") public Object config(){platform();return DataObj.create(service.engine.config(true));}
  @PutMapping("/config") @RequiresPermissions("monitor:frontend:edit") public Object save(@RequestBody JsonNode body){platform();return DataObj.create(service.engine.saveConfig(body));}
  @GetMapping("/summary") @RequiresPermissions("monitor:frontend:list") public Object summary(@RequestParam Map<String,String> query){platform();return DataObj.create(service.engine.summary(query));}
  @GetMapping("/events") @RequiresPermissions("monitor:frontend:list") public Object events(@RequestParam Map<String,String> query){platform();return DataObj.create(service.engine.events(query));}
  @GetMapping("/alerts") @RequiresPermissions("monitor:frontend:list") public Object alerts(@RequestParam Map<String,String> query){platform();return DataObj.create(service.engine.alertHistory(query));}
}
