package com.qadmin.modules.system.mail;

import java.util.ArrayList;
import java.util.List;

import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.OperLog;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.system.mail.dto.MailDto;
import com.qadmin.modules.system.mail.entity.MailAccount;
import com.qadmin.modules.system.mail.entity.MailTemplate;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RestController;

// 邮件控制器（对齐 NestJS mail.controller.ts，前缀 system/mail）
// 路由顺序：固定路径 account/list、account/enabled-list 须声明在 account/{id} 通配前
@RestController
@RequestMapping("system/mail")
public class MailController {

  private final MailService mailService;

  public MailController(MailService mailService) {
    this.mailService = mailService;
  }

  // ========== 账号 ==========

  // 分页查询账号
  @GetMapping("/account/list")
  @RequiresPermissions("system:mail-account:query")
  public PageTable accountList(@ModelAttribute MailDto.ReqMailAccountList query) {
    return mailService.accountList(query);
  }

  // 启用账号列表（模板下拉，无权限注解，对齐 NestJS accountEnabledList 返回 {data:[...]})
  @GetMapping("/account/enabled-list")
  public DataObj<List<MailAccount>> accountEnabledList() {
    return DataObj.create(mailService.accountEnabledList());
  }

  // 账号详情（编辑回显）。须声明在 account/list、account/enabled-list 之后
  @GetMapping("/account/{id}")
  @RequiresPermissions("system:mail-account:query")
  public DataObj<MailAccount> accountDetail(@PathVariable Integer id) {
    return DataObj.create(mailService.findAccountById(id));
  }

  // 新增账号
  @PostMapping("/account")
  @RepeatSubmit
  @RequiresPermissions("system:mail-account:add")
  @OperLog(title = "邮箱账号", businessType = OperLog.BusinessType.INSERT)
  public Object addAccount(@RequestBody MailDto.ReqSaveMailAccount dto) {
    dto.setId(null);
    mailService.addAccount(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑账号
  @PutMapping("/account")
  @RepeatSubmit
  @RequiresPermissions("system:mail-account:edit")
  @OperLog(title = "邮箱账号", businessType = OperLog.BusinessType.UPDATE)
  public Object updateAccount(@RequestBody MailDto.ReqSaveMailAccount dto) {
    mailService.updateAccount(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除账号（批量，逗号串）
  @DeleteMapping("/account/{ids}")
  @RequiresPermissions("system:mail-account:remove")
  public Object deleteAccount(@PathVariable String ids) {
    mailService.deleteAccount(splitIds(ids));
    return com.qadmin.common.Ok.success();
  }

  // ========== 模板 ==========

  // 分页查询模板
  @GetMapping("/template/list")
  @RequiresPermissions("system:mail-template:query")
  public PageTable templateList(@ModelAttribute MailDto.ReqMailTemplateList query) {
    return mailService.templateList(query);
  }

  // 模板详情（编辑回显）。须声明在 template/list 之后
  @GetMapping("/template/{id}")
  @RequiresPermissions("system:mail-template:query")
  public DataObj<MailTemplate> templateDetail(@PathVariable Integer id) {
    return DataObj.create(mailService.findTemplateById(id));
  }

  // 新增模板
  @PostMapping("/template")
  @RepeatSubmit
  @RequiresPermissions("system:mail-template:add")
  @OperLog(title = "邮件模板", businessType = OperLog.BusinessType.INSERT)
  public Object addTemplate(@RequestBody MailDto.ReqSaveMailTemplate dto) {
    dto.setId(null);
    mailService.addTemplate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑模板
  @PutMapping("/template")
  @RepeatSubmit
  @RequiresPermissions("system:mail-template:edit")
  @OperLog(title = "邮件模板", businessType = OperLog.BusinessType.UPDATE)
  public Object updateTemplate(@RequestBody MailDto.ReqSaveMailTemplate dto) {
    mailService.updateTemplate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除模板（批量，逗号串）
  @DeleteMapping("/template/{ids}")
  @RequiresPermissions("system:mail-template:remove")
  public Object deleteTemplate(@PathVariable String ids) {
    mailService.deleteTemplate(splitIds(ids));
    return com.qadmin.common.Ok.success();
  }

  // ========== 日志 / 发送 ==========

  // 分页查询发送日志
  @GetMapping("/log/list")
  @RequiresPermissions("system:mail-log:query")
  public PageTable logList(@ModelAttribute MailDto.ReqMailLogList query) {
    return mailService.logList(query);
  }

  // 发送测试邮件（对齐 NestJS sendTest 返回 {data:result}）
  @PostMapping("/send-test")
  @RepeatSubmit
  @RequiresPermissions("system:mail-template:edit")
  @OperLog(title = "邮件发送测试", businessType = OperLog.BusinessType.OTHER)
  public DataObj<MailSendResult> sendTest(@RequestBody MailDto.ReqSendMail dto) {
    return DataObj.create(mailService.send(dto.getTo(), dto.getTemplateCode(), dto.getParams()));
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
