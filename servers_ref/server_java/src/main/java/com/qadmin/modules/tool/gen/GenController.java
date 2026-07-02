package com.qadmin.modules.tool.gen;

import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.Keep;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.tool.gen.dto.GenDto;
import com.qadmin.modules.tool.gen.entity.GenTable;
import jakarta.servlet.http.HttpServletResponse;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.ModelAttribute;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;

// 代码生成控制器（对齐 NestJS gen.controller.ts）
// 路由顺序：固定路径须声明在 /{tableId} 通配前
@RestController
@RequestMapping("tool/gen")
public class GenController {

  private final GenService genService;

  public GenController(GenService genService) {
    this.genService = genService;
  }

  // 已导入的生成表分页
  @GetMapping("/list")
  @RequiresPermissions("tool:gen:list")
  public PageTable list(@ModelAttribute GenDto.ReqGenTableList query) {
    return genService.list(query);
  }

  // 数据库待导入表分页
  @GetMapping("/db/list")
  @RequiresPermissions("tool:gen:list")
  public PageTable dbList(@ModelAttribute GenDto.ReqDbTableList query) {
    return genService.listDbTables(query);
  }

  // 预览生成代码：返回 {路径: 源码}
  @GetMapping("/preview/{tableId}")
  @RequiresPermissions("tool:gen:preview")
  public DataObj<Map<String, String>> preview(@PathVariable Long tableId) {
    return DataObj.create(genService.preview(tableId));
  }

  // 生成代码到磁盘（gen_type=1 自定义路径 / 否则 cwd/codegen-output）
  @GetMapping("/genCode/{tableName}")
  @RequiresPermissions("tool:gen:code")
  public DataObj<Map<String, String>> genCode(@PathVariable String tableName) {
    return DataObj.create(genService.genCode(tableName));
  }

  // 多表打包下载 zip（前端 $download.zip 调用，@Keep 自写响应流）
  @GetMapping("/batchGenCode")
  @RequiresPermissions("tool:gen:code")
  @Keep
  public void batchGenCode(@RequestParam("tables") String tables, HttpServletResponse response) throws Exception {
    byte[] zip = genService.batchGenZip(splitStr(tables));
    response.reset();
    response.setContentType("application/octet-stream");
    response.setCharacterEncoding("utf-8");
    response.setHeader("Content-Disposition", "attachment; filename=\"qadmin.zip\"");
    response.setContentLength(zip.length);
    response.getOutputStream().write(zip);
    response.getOutputStream().flush();
  }

  // 同步数据库结构
  @GetMapping("/synchDb/{tableName}")
  @RequiresPermissions("tool:gen:edit")
  public Object synchDb(@PathVariable String tableName) {
    genService.synchDb(tableName, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 表 + 字段详情（editTable 用：res.data = {info, rows, tables}）。须声明在固定路径之后
  @GetMapping("/{tableId}")
  @RequiresPermissions("tool:gen:query")
  public DataObj<Map<String, Object>> getInfo(@PathVariable Long tableId) {
    GenTable table = genService.getInfo(tableId);
    Map<String, Object> data = new LinkedHashMap<>();
    data.put("info", table);
    data.put("rows", table.getColumns() == null ? Collections.emptyList() : table.getColumns());
    data.put("tables", Collections.emptyList());
    return DataObj.create(data);
  }

  // 导入表（tables=a,b 查询参数）
  @PostMapping("/importTable")
  @RepeatSubmit
  @RequiresPermissions("tool:gen:import")
  public Object importTable(@RequestParam(value = "tables", required = false) String tables) {
    genService.importTables(splitStr(tables), AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 修改生成配置
  @PutMapping
  @RepeatSubmit
  @RequiresPermissions("tool:gen:edit")
  public Object update(@RequestBody GenDto.ReqUpdateGenTable dto) {
    genService.update(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除生成配置（tableIds=a,b）
  @DeleteMapping("/{tableIds}")
  @RequiresPermissions("tool:gen:remove")
  public Object delete(@PathVariable String tableIds) {
    List<Long> ids = new ArrayList<>();
    for (String s : splitStr(tableIds)) ids.add(Long.valueOf(s));
    genService.delete(ids);
    return com.qadmin.common.Ok.success();
  }

  // 逗号串 → 非空字符串列表
  private List<String> splitStr(String str) {
    List<String> list = new ArrayList<>();
    if (str == null || str.isEmpty()) return list;
    for (String s : str.split(",")) {
      String t = s.trim();
      if (!t.isEmpty()) list.add(t);
    }
    return list;
  }
}
