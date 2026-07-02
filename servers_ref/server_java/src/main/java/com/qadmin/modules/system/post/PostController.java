package com.qadmin.modules.system.post;

import java.util.ArrayList;
import java.util.List;

import com.qadmin.common.DataObj;
import com.qadmin.common.Keep;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.OperLog;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.system.dict.DictService;
import com.qadmin.modules.system.post.dto.PostDto;
import com.qadmin.modules.system.post.entity.Post;
import com.qadmin.modules.system.post.excel.PostExcelUtil;
import jakarta.servlet.http.HttpServletResponse;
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

// 岗位管理控制器（对齐 NestJS post.controller.ts + server_go /system/post）
@RestController
@RequestMapping("system/post")
public class PostController {

  private final PostService postService;
  private final DictService dictService;

  public PostController(PostService postService, DictService dictService) {
    this.postService = postService;
    this.dictService = dictService;
  }

  // 分页查询岗位列表
  @GetMapping("/list")
  @RequiresPermissions("system:post:query")
  public PageTable list(@ModelAttribute PostDto.ReqPostList query) {
    return postService.list(query);
  }

  // 通过 id 查岗位（编辑回显）
  @GetMapping("/{postId}")
  @RequiresPermissions("system:post:query")
  public DataObj<Post> one(@PathVariable Integer postId) {
    return DataObj.create(postService.findById(postId));
  }

  // 新增岗位
  @PostMapping
  @RepeatSubmit
  @RequiresPermissions("system:post:add")
  @OperLog(title = "岗位管理", businessType = OperLog.BusinessType.INSERT)
  public Object add(@Valid @RequestBody PostDto.ReqAddPost dto) {
    postService.add(dto);
    return com.qadmin.common.Ok.success();
  }

  // 编辑岗位
  @PutMapping
  @RepeatSubmit
  @RequiresPermissions("system:post:edit")
  @OperLog(title = "岗位管理", businessType = OperLog.BusinessType.UPDATE)
  public Object update(@Valid @RequestBody PostDto.ReqUpdatePost dto) {
    postService.update(dto);
    return com.qadmin.common.Ok.success();
  }

  // 删除岗位（批量，逗号串）
  @DeleteMapping("/{postIds}")
  @RequiresPermissions("system:post:remove")
  @OperLog(title = "岗位管理", businessType = OperLog.BusinessType.DELETE)
  public Object delete(@PathVariable String postIds) {
    postService.delete(splitIds(postIds));
    return com.qadmin.common.Ok.success();
  }

  // 导出岗位（xlsx，status 字典翻译）。@Keep 自写响应流
  @PostMapping("/export")
  @RepeatSubmit
  @RequiresPermissions("system:post:export")
  @Keep
  @OperLog(title = "岗位管理", businessType = OperLog.BusinessType.EXPORT, isSaveResponseData = false)
  public void export(@ModelAttribute PostDto.ReqPostList query, HttpServletResponse response) {
    // 导出取全量（大页）
    query.setPageNum(1L);
    query.setPageSize(10000L);
    @SuppressWarnings("unchecked")
    List<Post> rows = (List<Post>) postService.list(query).getRows();
    PostExcelUtil.export(response, rows, dictService.getDictDataByDictType("sys_normal_disable"));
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
