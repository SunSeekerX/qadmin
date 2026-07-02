package com.qadmin.modules.monitor.log;

import java.util.ArrayList;
import java.util.List;

import com.qadmin.common.Keep;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.OperLog;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.monitor.log.dto.LogDto;
import com.qadmin.modules.monitor.log.entity.Logininfor;
import com.qadmin.modules.monitor.log.excel.ExcelExporter;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;
import jakarta.servlet.http.HttpServletResponse;

// 日志管理控制器（对齐 NestJS log.controller.ts + server_go /monitor/operlog、/monitor/logininfor）
@RestController
@RequestMapping("monitor")
public class LogController {

  private final LogService logService;

  public LogController(LogService logService) {
    this.logService = logService;
  }

  // ========== 操作日志 ==========

  // 分页查询操作记录
  @GetMapping("/operlog/list")
  @RequiresPermissions("monitor:operlog:query")
  public PageTable operLogList(@ModelAttribute LogDto.ReqOperLog query,
                               @RequestParam(value = "params[beginTime]", required = false) String beginTime,
                               @RequestParam(value = "params[endTime]", required = false) String endTime) {
    query.setBeginTime(beginTime);
    query.setEndTime(endTime);
    return logService.operLogList(query);
  }

  // 清空操作记录（须声明在 :operLogIds 通配前）
  @DeleteMapping("/operlog/clean")
  @RequiresPermissions("monitor:operlog:remove")
  @OperLog(title = "日志管理", businessType = OperLog.BusinessType.CLEAN)
  public Object cleanOperLog() {
    logService.cleanOperLog();
    return com.qadmin.common.Ok.success();
  }

  // 删除操作日志（批量，逗号串）
  @DeleteMapping("/operlog/{operLogIds}")
  @RequiresPermissions("monitor:operlog:remove")
  @OperLog(title = "日志管理", businessType = OperLog.BusinessType.DELETE)
  public Object deleteOperLog(@PathVariable String operLogIds) {
    logService.deleteOperLog(splitIds(operLogIds));
    return com.qadmin.common.Ok.success();
  }

  // 导出操作日志（xlsx）
  @PostMapping("/operlog/export")
  @RepeatSubmit
  @RequiresPermissions("monitor:operlog:export")
  @Keep
  @OperLog(title = "日志管理", businessType = OperLog.BusinessType.EXPORT, isSaveResponseData = false)
  public void exportOperLog(@ModelAttribute LogDto.ReqOperLog query,
                            @RequestParam(value = "params[beginTime]", required = false) String beginTime,
                            @RequestParam(value = "params[endTime]", required = false) String endTime,
                            HttpServletResponse response) {
    query.setBeginTime(beginTime);
    query.setEndTime(endTime);
    List<?> rows = logService.operLogList(query).getRows();
    ExcelExporter.write(response, "operlog", com.qadmin.modules.monitor.log.entity.OperLog.class, rows);
  }

  // ========== 登录日志 ==========

  // 分页查询登录日志
  @GetMapping("/logininfor/list")
  @RequiresPermissions("monitor:logininfor:query")
  public PageTable logininforList(@ModelAttribute LogDto.ReqLogininfor query,
                                  @RequestParam(value = "params[beginTime]", required = false) String beginTime,
                                  @RequestParam(value = "params[endTime]", required = false) String endTime) {
    query.setBeginTime(beginTime);
    query.setEndTime(endTime);
    return logService.logininforList(query);
  }

  // 清空登录日志（须声明在 :logininforIds 通配前）
  @DeleteMapping("/logininfor/clean")
  @RequiresPermissions("monitor:logininfor:remove")
  @OperLog(title = "日志记录", businessType = OperLog.BusinessType.CLEAN)
  public Object cleanLogininfor() {
    logService.cleanLogininfor();
    return com.qadmin.common.Ok.success();
  }

  // 删除登录日志（批量，逗号串）
  @DeleteMapping("/logininfor/{logininforIds}")
  @RequiresPermissions("monitor:logininfor:remove")
  @OperLog(title = "日志记录", businessType = OperLog.BusinessType.DELETE)
  public Object deleteLogininfor(@PathVariable String logininforIds) {
    logService.deleteLogininfor(splitIds(logininforIds));
    return com.qadmin.common.Ok.success();
  }

  // 导出登录日志（xlsx）
  @PostMapping("/logininfor/export")
  @RepeatSubmit
  @RequiresPermissions("monitor:logininfor:export")
  @Keep
  @OperLog(title = "日志记录", businessType = OperLog.BusinessType.EXPORT, isSaveResponseData = false)
  public void exportLogininfor(@ModelAttribute LogDto.ReqLogininfor query,
                               @RequestParam(value = "params[beginTime]", required = false) String beginTime,
                               @RequestParam(value = "params[endTime]", required = false) String endTime,
                               HttpServletResponse response) {
    query.setBeginTime(beginTime);
    query.setEndTime(endTime);
    List<?> rows = logService.logininforList(query).getRows();
    ExcelExporter.write(response, "logininfor", Logininfor.class, rows);
  }

  // 逗号串 → id 列表
  private List<Integer> splitIds(String ids) {
    List<Integer> list = new ArrayList<>();
    if (ids == null || ids.isEmpty()) return list;
    for (String s : ids.split(",")) {
      String t = s.trim();
      if (!t.isEmpty()) list.add(Integer.valueOf(t));
    }
    return list;
  }
}
