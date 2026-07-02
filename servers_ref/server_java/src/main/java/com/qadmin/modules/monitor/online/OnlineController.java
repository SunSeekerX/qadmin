package com.qadmin.modules.monitor.online;

import com.qadmin.common.PageTable;
import com.qadmin.common.anno.OperLog;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.monitor.online.dto.OnlineDto;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RestController;

// 在线用户控制器（对齐 NestJS online.controller.ts + server_go /monitor/online）
@RestController
@RequestMapping("monitor/online")
public class OnlineController {

  private final OnlineService onlineService;

  public OnlineController(OnlineService onlineService) {
    this.onlineService = onlineService;
  }

  // 查询在线用户
  @GetMapping("/list")
  @RequiresPermissions("monitor:online:query")
  public PageTable online(@ModelAttribute OnlineDto.ReqOnline query) {
    return onlineService.online(query);
  }

  // 强退（businessType=8 强退）
  @DeleteMapping("/{tokenKey}")
  @RequiresPermissions("monitor:online:forceLogout")
  @OperLog(title = "强退用户", businessType = OperLog.BusinessType.FORCE)
  public Object forceLogout(@PathVariable String tokenKey) {
    onlineService.forceLogout(tokenKey);
    return com.qadmin.common.Ok.success();
  }
}
