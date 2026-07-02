package com.qadmin.modules.infra.api_log;

import com.qadmin.common.PageTable;
import com.qadmin.common.anno.OperLog;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.infra.api_log.dto.ApiLogDto;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;

// API 日志控制器（对齐 NestJS api_log.controller.ts，前缀 infra/api-log）
@RestController
@RequestMapping("infra/api-log")
public class ApiLogController {

  private final ApiLogService apiLogService;

  public ApiLogController(ApiLogService apiLogService) {
    this.apiLogService = apiLogService;
  }

  // 分页查询访问日志
  @GetMapping("/access/list")
  @RequiresPermissions("infra:api-access-log:query")
  public PageTable accessList(@ModelAttribute ApiLogDto.ReqApiAccessLogList query,
                              @RequestParam(value = "params[beginTime]", required = false) String beginTime,
                              @RequestParam(value = "params[endTime]", required = false) String endTime) {
    query.setBeginTime(beginTime);
    query.setEndTime(endTime);
    return apiLogService.accessList(query);
  }

  // 分页查询错误日志
  @GetMapping("/error/list")
  @RequiresPermissions("infra:api-error-log:query")
  public PageTable errorList(@ModelAttribute ApiLogDto.ReqApiErrorLogList query) {
    return apiLogService.errorList(query);
  }

  // 更新错误日志处理状态（1已处理 2已忽略）
  @PutMapping("/error/{id}/process")
  @RepeatSubmit
  @RequiresPermissions("infra:api-error-log:edit")
  @OperLog(title = "API错误日志", businessType = OperLog.BusinessType.UPDATE)
  public Object process(@PathVariable Long id, @RequestParam("status") String status) {
    apiLogService.updateErrorProcess(id, status);
    return com.qadmin.common.Ok.success();
  }

  // 清空访问日志
  @DeleteMapping("/access/clean")
  @RequiresPermissions("infra:api-access-log:remove")
  @OperLog(title = "API访问日志", businessType = OperLog.BusinessType.CLEAN)
  public Object clean() {
    apiLogService.cleanAccess();
    return com.qadmin.common.Ok.success();
  }
}
