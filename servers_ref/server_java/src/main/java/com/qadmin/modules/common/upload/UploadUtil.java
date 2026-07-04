package com.qadmin.modules.common.upload;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.time.LocalDate;
import java.time.format.DateTimeFormatter;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Set;
import java.util.UUID;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.web.multipart.MultipartFile;

import com.qadmin.common.ApiException;

// 文件落盘工具（纯函数式静态方法），对齐 server_go upload_handler.go + NestJS common/upload.controller.ts
// 规则：保存到 uploadPath/<yyyy-MM-dd>/<uuid无横杠>.<ext>，URL 路径 /upload/日期/文件名
public final class UploadUtil {

  private static final Logger log = LoggerFactory.getLogger(UploadUtil.class);

  private static final DateTimeFormatter DATE_FMT = DateTimeFormatter.ofPattern("yyyy-MM-dd");

  // 单文件大小上限 20MB（对齐 NestJS UPLOAD_MAX_FILE_SIZE）
  public static final long MAX_FILE_SIZE = 20L * 1024 * 1024;

  // 通用上传白名单：图片 + 常见文档；显式挡 .html/.svg/.js/可执行等（同源静态托管下可被利用做 XSS/钓鱼），对齐 NestJS uploadFileFilter
  private static final Set<String> ALLOWED_EXTS = Set.of(
      "jpg", "jpeg", "png", "gif", "webp", "bmp", "ico",
      "pdf", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "csv", "txt", "zip");

  private UploadUtil() {}

  // 保存单个文件并返回 {fileName, originalname, mimetype, size}
  // fileName 为对外可访问的 URL 路径（/upload/日期/文件名）
  public static Map<String, Object> save(MultipartFile file, String uploadPath) {
    if (file == null || file.isEmpty()) throw new ApiException("请选择文件");
    if (uploadPath == null || uploadPath.isBlank()) throw new ApiException("创建目录失败");

    String originalName = file.getOriginalFilename();
    String contentType = file.getContentType();

    // 扩展名白名单校验（非白名单一律拒绝，含无扩展名），防同源静态托管下 XSS/钓鱼
    String whitelistExt = originalExt(originalName);
    if (!ALLOWED_EXTS.contains(whitelistExt)) {
      throw new ApiException("不支持的上传文件类型: " + (whitelistExt.isEmpty() ? "无扩展名" : "." + whitelistExt));
    }
    // 单文件大小上限校验
    if (file.getSize() > MAX_FILE_SIZE) throw new ApiException("上传文件超过大小上限 20MB");

    String dateDir = LocalDate.now().format(DATE_FMT);

    // 创建日期目录
    File dir = new File(uploadPath, dateDir);
    if (!dir.exists() && !dir.mkdirs()) throw new ApiException("创建目录失败");

    // 取扩展名：原文件名有则用，无则从 mimetype 推导（image/jpeg -> .jpeg）
    String ext = extractExt(originalName, contentType);
    String fileName = UUID.randomUUID().toString().replace("-", "") + ext;

    File dest = new File(dir, fileName);
    try {
      file.transferTo(dest);
    } catch (IOException | IllegalStateException e) {
      // 落盘失败必须打印完整堆栈
      log.error("save upload file failed", e);
      throw new ApiException("保存文件失败");
    }

    Map<String, Object> result = new LinkedHashMap<>();
    result.put("fileName", "/upload/" + dateDir + "/" + fileName);
    result.put("originalname", originalName);
    result.put("mimetype", contentType);
    result.put("size", file.getSize());
    return result;
  }

  // 仅落盘并返回 URL 路径（头像上传用，前端只取 imgUrl）
  public static String saveAndGetUrl(MultipartFile file, String uploadPath) {
    return (String) save(file, uploadPath).get("fileName");
  }

  // 白名单校验用扩展名（仅取原文件名后缀，不含点，小写）：无扩展名返回空串
  private static String originalExt(String originalName) {
    if (originalName == null) return "";
    int dot = originalName.lastIndexOf('.');
    return dot >= 0 ? originalName.substring(dot + 1).toLowerCase() : "";
  }

  // 提取扩展名（含点）：原文件名优先，否则按 mimetype 子类型推导
  private static String extractExt(String originalName, String contentType) {
    if (originalName != null) {
      int dot = originalName.lastIndexOf('.');
      if (dot >= 0) return originalName.substring(dot).toLowerCase();
    }
    if (contentType != null && !contentType.isBlank()) {
      // image/jpeg;charset=... -> jpeg
      String mediaType = contentType.split(";", 2)[0].trim();
      String[] parts = mediaType.split("/", 2);
      if (parts.length == 2 && !parts[1].isBlank()) return "." + parts[1].trim();
    }
    return "";
  }
}
