package com.qadmin.modules.system.notify;

import java.util.ArrayList;
import java.util.List;

import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.system.notify.dto.NotifyDto;
import com.qadmin.modules.system.notify.entity.NotifyTemplate;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RestController;

// 站内信控制器（对齐 NestJS notify.controller.ts，@Controller('system/notify')）
// 路由顺序：固定路径 /template/list 须声明在 /template/{id} 通配前
@RestController
@RequestMapping("system/notify")
public class NotifyController {

  private final NotifyService notifyService;

  public NotifyController(NotifyService notifyService) {
    this.notifyService = notifyService;
  }

  // ========== 模板管理 ==========

  // 分页查询模板
  @GetMapping("/template/list")
  @RequiresPermissions("system:notify-template:query")
  public PageTable templateList(@ModelAttribute NotifyDto.ReqTemplateList query) {
    return notifyService.templateList(query);
  }

  // 模板详情（编辑回显）。须声明在 /template/list 之后
  @GetMapping("/template/{id}")
  @RequiresPermissions("system:notify-template:query")
  public DataObj<NotifyTemplate> templateDetail(@PathVariable Integer id) {
    return DataObj.create(notifyService.findTemplateById(id));
  }

  // 新增模板
  @PostMapping("/template")
  @RepeatSubmit
  @RequiresPermissions("system:notify-template:add")
  public Object addTemplate(@RequestBody NotifyDto.ReqSaveTemplate dto) {
    dto.setId(null);
    notifyService.addTemplate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑模板
  @PutMapping("/template")
  @RepeatSubmit
  @RequiresPermissions("system:notify-template:edit")
  public Object updateTemplate(@RequestBody NotifyDto.ReqSaveTemplate dto) {
    notifyService.updateTemplate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除模板（批量，逗号串）
  @DeleteMapping("/template/{ids}")
  @RequiresPermissions("system:notify-template:remove")
  public Object deleteTemplate(@PathVariable String ids) {
    notifyService.deleteTemplate(splitIds(ids));
    return com.qadmin.common.Ok.success();
  }

  // 按模板发送站内信（测试/手动）
  @PostMapping("/send-test")
  @RepeatSubmit
  @RequiresPermissions("system:notify-template:edit")
  public Object sendTest(@RequestBody NotifyDto.ReqSendNotify dto) {
    notifyService.send(dto.getTemplateCode(), dto.getUserId(), dto.getParams());
    return com.qadmin.common.Ok.success();
  }

  // ========== 我的消息 ==========

  // 我的站内信分页（当前登录用户）
  @GetMapping("/message/my-list")
  public PageTable myList(@ModelAttribute NotifyDto.ReqMyMessageList query) {
    return notifyService.myList(AuthHolder.userId(), query);
  }

  // 未读数量
  @GetMapping("/message/unread-count")
  public DataObj<Long> unreadCount() {
    return DataObj.create(notifyService.unreadCount(AuthHolder.userId()));
  }

  // 标记已读（仅本人）
  @PutMapping("/message/read")
  @RepeatSubmit
  public Object read(@RequestBody NotifyDto.ReqRead dto) {
    notifyService.markRead(AuthHolder.userId(), dto.getIds());
    return com.qadmin.common.Ok.success();
  }

  // 全部已读（仅本人）
  @PutMapping("/message/read-all")
  @RepeatSubmit
  public Object readAll() {
    notifyService.markAllRead(AuthHolder.userId());
    return com.qadmin.common.Ok.success();
  }

  // 删除我的消息（批量，逗号串，仅本人）
  @DeleteMapping("/message/{ids}")
  public Object deleteMessage(@PathVariable String ids) {
    notifyService.deleteMessage(AuthHolder.userId(), splitIds(ids));
    return com.qadmin.common.Ok.success();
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
