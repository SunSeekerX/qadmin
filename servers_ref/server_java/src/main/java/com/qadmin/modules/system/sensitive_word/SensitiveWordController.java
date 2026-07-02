package com.qadmin.modules.system.sensitive_word;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.system.sensitive_word.dto.SensitiveWordDto;
import com.qadmin.modules.system.sensitive_word.entity.SensitiveWord;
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

// 敏感词控制器（对齐 NestJS sensitive_word.controller.ts，路由前缀 system/sensitive-word）
// 路由顺序：固定路径 /list、/test 须声明在 /{id} 通配前
@RestController
@RequestMapping("system/sensitive-word")
public class SensitiveWordController {

  private final SensitiveWordService sensitiveWordService;

  public SensitiveWordController(SensitiveWordService sensitiveWordService) {
    this.sensitiveWordService = sensitiveWordService;
  }

  // 分页查询敏感词
  @GetMapping("/list")
  @RequiresPermissions("system:sensitive-word:query")
  public PageTable list(@ModelAttribute SensitiveWordDto.ReqSensitiveWordList query) {
    return sensitiveWordService.list(query);
  }

  // 检测文本是否含敏感词（无权限注解，对齐 NestJS test 端点）→ data:{valid,words,replaced}
  @PostMapping("/test")
  public DataObj<Map<String, Object>> test(@RequestBody SensitiveWordDto.ReqSensitiveTest dto) {
    List<String> words = sensitiveWordService.validate(dto.getText());
    Map<String, Object> data = new LinkedHashMap<>();
    data.put("valid", words.isEmpty());
    data.put("words", words);
    data.put("replaced", sensitiveWordService.replace(dto.getText()));
    return DataObj.create(data);
  }

  // 敏感词详情（编辑回显）。须声明在 /list、/test 之后
  @GetMapping("/{id}")
  @RequiresPermissions("system:sensitive-word:query")
  public DataObj<SensitiveWord> one(@PathVariable Integer id) {
    return DataObj.create(sensitiveWordService.findById(id));
  }

  // 新增敏感词
  @PostMapping
  @RepeatSubmit
  @RequiresPermissions("system:sensitive-word:add")
  public Object add(@Valid @RequestBody SensitiveWordDto.ReqSaveSensitiveWord dto) {
    dto.setId(null);
    sensitiveWordService.addOrUpdate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑敏感词
  @PutMapping
  @RepeatSubmit
  @RequiresPermissions("system:sensitive-word:edit")
  public Object update(@Valid @RequestBody SensitiveWordDto.ReqSaveSensitiveWord dto) {
    sensitiveWordService.addOrUpdate(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除敏感词（批量，逗号串）
  @DeleteMapping("/{ids}")
  @RequiresPermissions("system:sensitive-word:remove")
  public Object delete(@PathVariable String ids) {
    sensitiveWordService.delete(splitIds(ids));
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
