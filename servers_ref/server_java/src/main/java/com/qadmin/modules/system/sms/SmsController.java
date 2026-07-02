package com.qadmin.modules.system.sms;

import java.util.ArrayList;
import java.util.List;

import com.qadmin.common.DataObj;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.OperLog;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.system.sms.dto.SmsDto;
import com.qadmin.modules.system.sms.entity.SmsChannel;
import com.qadmin.modules.system.sms.entity.SmsTemplate;
import com.qadmin.modules.system.sms.sender.SmsSendResult;
import jakarta.validation.Valid;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RestController;

// 短信控制器（对齐 NestJS sms.controller.ts）。固定路径须声明在 /{id} 通配前
@RestController
@RequestMapping("system/sms")
public class SmsController {

  private final SmsService smsService;

  public SmsController(SmsService smsService) {
    this.smsService = smsService;
  }

  // ========== 渠道 ==========

  // 分页查询渠道
  @GetMapping("/channel/list")
  @RequiresPermissions("system:sms-channel:query")
  public PageTable channelList(@ModelAttribute SmsDto.ReqSmsChannelList query) {
    return smsService.channelList(query);
  }

  // 启用渠道列表（模板下拉）。仅需登录、不挂权限（对齐 NestJS：发短信下拉全站可用）。须声明在 /channel/{id} 之前
  @GetMapping("/channel/enabled-list")
  public DataObj<List<SmsChannel>> channelEnabledList() {
    return DataObj.create(smsService.channelEnabledList());
  }

  // 渠道详情
  @GetMapping("/channel/{id}")
  @RequiresPermissions("system:sms-channel:query")
  public DataObj<SmsChannel> channelDetail(@PathVariable Integer id) {
    return DataObj.create(smsService.findChannelById(id));
  }

  // 新增渠道
  @PostMapping("/channel")
  @RepeatSubmit
  @RequiresPermissions("system:sms-channel:add")
  @OperLog(title = "短信渠道", businessType = OperLog.BusinessType.INSERT)
  public Object addChannel(@RequestBody @Valid SmsDto.ReqAddSmsChannel dto) {
    smsService.addChannel(dto);
    return com.qadmin.common.Ok.success();
  }

  // 编辑渠道
  @PutMapping("/channel")
  @RepeatSubmit
  @RequiresPermissions("system:sms-channel:edit")
  @OperLog(title = "短信渠道", businessType = OperLog.BusinessType.UPDATE)
  public Object updateChannel(@RequestBody @Valid SmsDto.ReqUpdateSmsChannel dto) {
    smsService.updateChannel(dto);
    return com.qadmin.common.Ok.success();
  }

  // 删除渠道（批量，逗号串）
  @DeleteMapping("/channel/{ids}")
  @RequiresPermissions("system:sms-channel:remove")
  public Object deleteChannel(@PathVariable String ids) {
    smsService.deleteChannel(splitIds(ids));
    return com.qadmin.common.Ok.success();
  }

  // ========== 模板 ==========

  // 分页查询模板
  @GetMapping("/template/list")
  @RequiresPermissions("system:sms-template:query")
  public PageTable templateList(@ModelAttribute SmsDto.ReqSmsTemplateList query) {
    return smsService.templateList(query);
  }

  // 模板详情
  @GetMapping("/template/{id}")
  @RequiresPermissions("system:sms-template:query")
  public DataObj<SmsTemplate> templateDetail(@PathVariable Integer id) {
    return DataObj.create(smsService.findTemplateById(id));
  }

  // 新增模板
  @PostMapping("/template")
  @RepeatSubmit
  @RequiresPermissions("system:sms-template:add")
  @OperLog(title = "短信模板", businessType = OperLog.BusinessType.INSERT)
  public Object addTemplate(@RequestBody @Valid SmsDto.ReqAddSmsTemplate dto) {
    smsService.addTemplate(dto);
    return com.qadmin.common.Ok.success();
  }

  // 编辑模板
  @PutMapping("/template")
  @RepeatSubmit
  @RequiresPermissions("system:sms-template:edit")
  @OperLog(title = "短信模板", businessType = OperLog.BusinessType.UPDATE)
  public Object updateTemplate(@RequestBody @Valid SmsDto.ReqUpdateSmsTemplate dto) {
    smsService.updateTemplate(dto);
    return com.qadmin.common.Ok.success();
  }

  // 删除模板（批量，逗号串）
  @DeleteMapping("/template/{ids}")
  @RequiresPermissions("system:sms-template:remove")
  public Object deleteTemplate(@PathVariable String ids) {
    smsService.deleteTemplate(splitIds(ids));
    return com.qadmin.common.Ok.success();
  }

  // ========== 日志 / 发送 ==========

  // 分页查询发送日志
  @GetMapping("/log/list")
  @RequiresPermissions("system:sms-log:query")
  public PageTable logList(@ModelAttribute SmsDto.ReqSmsLogList query) {
    return smsService.logList(query);
  }

  // 发送测试短信（返回发送结果）
  @PostMapping("/send-test")
  @RepeatSubmit
  @RequiresPermissions("system:sms-template:edit")
  @OperLog(title = "短信发送测试", businessType = OperLog.BusinessType.OTHER)
  public DataObj<SmsSendResult> sendTest(@RequestBody @Valid SmsDto.ReqSendSms dto) {
    return DataObj.create(smsService.sendSms(dto.getMobile(), dto.getTemplateCode(), dto.getParams()));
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
