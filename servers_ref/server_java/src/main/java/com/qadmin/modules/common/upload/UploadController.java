package com.qadmin.modules.common.upload;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;

import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;
import org.springframework.web.multipart.MultipartFile;

import com.qadmin.common.ApiException;
import com.qadmin.common.DataObj;
import com.qadmin.config.AppProperties;

// 文件上传，对齐 NestJS common/upload.controller.ts + server_go upload_handler.go
@RestController
@RequestMapping("common")
public class UploadController {

  // 多文件上传数量上限（对齐 NestJS FilesInterceptor('files', 20)）
  private static final int MAX_FILES = 20;

  private final AppProperties props;

  public UploadController(AppProperties props) {
    this.props = props;
  }

  // 单文件上传，字段名 file，返回 {fileName,originalname,mimetype,size}。仅需登录（对齐 NestJS 无权限注解）
  @PostMapping("/upload")
  public Object upload(@RequestParam("file") MultipartFile file) {
    return DataObj.create(UploadUtil.save(file, props.getUploadPath()));
  }

  // 多文件上传，字段名 files，最多 20 个，返回数组。仅需登录（对齐 NestJS 无权限注解）
  @PostMapping("/uploads")
  public Object uploads(@RequestParam("files") List<MultipartFile> files) {
    if (files == null || files.isEmpty()) throw new ApiException("请选择文件");
    if (files.size() > MAX_FILES) throw new ApiException("一次最多上传 " + MAX_FILES + " 个文件");
    List<Map<String, Object>> results = new ArrayList<>();
    for (MultipartFile file : files) {
      results.add(UploadUtil.save(file, props.getUploadPath()));
    }
    return DataObj.create(results);
  }
}
