package com.qadmin.modules.system.notice;

import java.util.ArrayList;
import java.util.List;

import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.OperLog;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.system.notice.dto.NoticeDto;
import com.qadmin.modules.system.notice.entity.Notice;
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

// 通知公告控制器（对齐 NestJS notice.controller.ts + server_go /system/notice）
// 路由顺序：固定路径 /list 须声明在 /{noticeId} 通配前
@RestController
@RequestMapping("system/notice")
public class NoticeController {

  private final NoticeService noticeService;

  public NoticeController(NoticeService noticeService) {
    this.noticeService = noticeService;
  }

  // 分页查询公告列表
  @GetMapping("/list")
  @RequiresPermissions("system:notice:query")
  public PageTable list(@ModelAttribute NoticeDto.ReqNoticeList query) {
    return noticeService.list(query);
  }

  // 通过 id 查公告（编辑回显）。须声明在 /list 之后
  @GetMapping("/{noticeId}")
  @RequiresPermissions("system:notice:query")
  public DataObj<Notice> one(@PathVariable Integer noticeId) {
    return DataObj.create(noticeService.findById(noticeId));
  }

  // 新增公告
  @PostMapping
  @RepeatSubmit
  @RequiresPermissions("system:notice:add")
  @OperLog(title = "通知公告", businessType = OperLog.BusinessType.INSERT)
  public Object add(@Valid @RequestBody NoticeDto.ReqSaveNotice dto) {
    dto.setNoticeId(null);
    noticeService.addOrUpdate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑公告
  @PutMapping
  @RepeatSubmit
  @RequiresPermissions("system:notice:edit")
  @OperLog(title = "通知公告", businessType = OperLog.BusinessType.UPDATE)
  public Object update(@Valid @RequestBody NoticeDto.ReqSaveNotice dto) {
    noticeService.addOrUpdate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除公告（批量，逗号串）
  @DeleteMapping("/{noticeIds}")
  @RequiresPermissions("system:notice:remove")
  @OperLog(title = "通知公告", businessType = OperLog.BusinessType.DELETE)
  public Object delete(@PathVariable String noticeIds) {
    noticeService.delete(splitIds(noticeIds));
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
