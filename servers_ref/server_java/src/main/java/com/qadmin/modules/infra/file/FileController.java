package com.qadmin.modules.infra.file;

import java.io.IOException;
import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.qadmin.common.ApiException;
import com.qadmin.common.AuthHolder;
import com.qadmin.common.DataObj;
import com.qadmin.common.Keep;
import com.qadmin.common.PageTable;
import com.qadmin.common.anno.RepeatSubmit;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.modules.infra.file.dto.FileDto;
import com.qadmin.modules.infra.file.entity.FileRecord;
import jakarta.servlet.http.HttpServletResponse;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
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
import org.springframework.web.multipart.MultipartFile;

// 文件管理控制器（对齐 NestJS infra/file/file.controller.ts）
@RestController
@RequestMapping("infra/file")
public class FileController {

  private static final Logger log = LoggerFactory.getLogger(FileController.class);
  private final FileService fileService;

  public FileController(FileService fileService) {
    this.fileService = fileService;
  }

  // 上传文件（字段名 file），返回 {id,name,url,size}
  @PostMapping("/upload")
  @RepeatSubmit
  @RequiresPermissions("infra:file:add")
  public Object upload(@RequestParam("file") MultipartFile file) {
    FileRecord record = fileService.upload(file);
    Map<String, Object> data = new LinkedHashMap<>();
    data.put("id", record.getId());
    data.put("name", record.getName());
    data.put("url", record.getUrl());
    data.put("size", record.getSize());
    return DataObj.create(data);
  }

  // 下载文件（需登录 + 权限，对齐 NestJS @RequiresPermissions('infra:file:query')，防越权下载）。@Keep 自写响应流
  @GetMapping("/download/{id}")
  @RequiresPermissions("infra:file:query")
  @Keep
  public void download(@PathVariable Integer id, HttpServletResponse response) {
    FileService.FileContent fc = fileService.getContent(id);
    FileRecord record = fc.getRecord();
    String type = record.getType() == null || record.getType().isEmpty() ? "application/octet-stream" : record.getType();
    String fileName = URLEncoder.encode(record.getName() == null ? "" : record.getName(), StandardCharsets.UTF_8);
    response.setContentType(type);
    response.setHeader("Content-Disposition", "attachment; filename=\"" + fileName + "\"");
    try {
      response.getOutputStream().write(fc.getContent());
      response.getOutputStream().flush();
    } catch (IOException e) {
      log.error("download file failed id={}", id, e);
      throw new ApiException("下载文件失败");
    }
  }

  // ========== 存储配置（固定路径声明在文件通用路由前，避免段冲突误判） ==========

  // 分页查询存储配置
  @GetMapping("/config/list")
  @RequiresPermissions("infra:file-config:query")
  public PageTable configList(@ModelAttribute FileDto.ReqFileConfigList query) {
    return fileService.configList(query);
  }

  // 新增存储配置
  @PostMapping("/config")
  @RepeatSubmit
  @RequiresPermissions("infra:file-config:add")
  public Object addConfig(@RequestBody FileDto.ReqSaveFileConfig dto) {
    dto.setId(null);
    fileService.addConfig(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 编辑存储配置
  @PutMapping("/config")
  @RepeatSubmit
  @RequiresPermissions("infra:file-config:edit")
  public Object updateConfig(@RequestBody FileDto.ReqSaveFileConfig dto) {
    fileService.updateConfig(dto, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 设为主配置
  @PutMapping("/config/{id}/master")
  @RepeatSubmit
  @RequiresPermissions("infra:file-config:edit")
  public Object setMaster(@PathVariable Integer id) {
    fileService.setMaster(id, AuthHolder.userName());
    return com.qadmin.common.Ok.success();
  }

  // 删除存储配置（批量，逗号串）
  @DeleteMapping("/config/{ids}")
  @RequiresPermissions("infra:file-config:remove")
  public Object deleteConfig(@PathVariable String ids) {
    fileService.deleteConfig(splitIds(ids));
    return com.qadmin.common.Ok.success();
  }

  // ========== 文件 ==========

  // 分页查询文件
  @GetMapping("/list")
  @RequiresPermissions("infra:file:query")
  public PageTable list(@ModelAttribute FileDto.ReqFileList query) {
    return fileService.fileList(query);
  }

  // 删除文件（批量，逗号串）。须声明在 /config 等固定路径之后
  @DeleteMapping("/{ids}")
  @RequiresPermissions("infra:file:remove")
  public Object delete(@PathVariable String ids) {
    fileService.deleteFile(splitIds(ids));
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
