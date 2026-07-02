package com.qadmin.biz.isay;

import java.util.ArrayList;
import java.util.List;

import com.qadmin.biz.isay.dto.IsayDto;
import com.qadmin.biz.isay.entity.Isay;
import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.Public;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RestController;

// 随言（微语）控制器（对齐 NestJS biz/isay isay.controller.ts）
// biz 分页响应走嵌套 data.rows/data.total（前端 isay/index.vue 读 res.data.rows），故分页用 DataObj.create(PageTable)
// 路由顺序：固定路径 /public、/list 须声明在 /{id} 通配前
@RestController
@RequestMapping("isay")
public class IsayController {

  private final IsayService isayService;

  public IsayController(IsayService isayService) {
    this.isayService = isayService;
  }

  // 新增随言（createBy/updateBy 置当前用户名）
  @PostMapping
  @RepeatSubmit
  @RequiresPermissions("biz:isay:add")
  public Object add(@RequestBody IsayDto.ReqAddIsay dto) {
    isayService.add(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 公开列表（免登录，status 强制 0，只返回 id/content/createTime）
  @Public
  @GetMapping("/public")
  public DataObj<PageTable> publicList(@ModelAttribute IsayDto.ReqIsayList query) {
    query.setStatus("0");
    return DataObj.create(isayService.publicList(query));
  }

  // 后台分页列表
  @GetMapping("/list")
  @RequiresPermissions("biz:isay:query")
  public DataObj<PageTable> list(@ModelAttribute IsayDto.ReqIsayList query) {
    return DataObj.create(isayService.list(query));
  }

  // 详情（须声明在 /list、/public 之后）
  @GetMapping("/{id}")
  @RequiresPermissions("biz:isay:query")
  public DataObj<Isay> one(@PathVariable Integer id) {
    return DataObj.create(isayService.findById(id));
  }

  // 编辑随言（只改 content/status，updateBy 置当前用户名）
  @PutMapping
  @RepeatSubmit
  @RequiresPermissions("biz:isay:edit")
  public Object update(@RequestBody IsayDto.ReqUpdateIsay dto) {
    isayService.update(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 批量删除（逗号串 → split → WHERE IN）
  @DeleteMapping("/{ids}")
  @RequiresPermissions("biz:isay:remove")
  public Object delete(@PathVariable String ids) {
    isayService.delete(splitIds(ids));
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
