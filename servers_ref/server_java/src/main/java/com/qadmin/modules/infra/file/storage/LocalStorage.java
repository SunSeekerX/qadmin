package com.qadmin.modules.infra.file.storage;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;

import com.qadmin.common.ApiException;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

// 本地磁盘存储（对齐 NestJS storage/file_storage.ts LocalStorage）
// 落盘到 basePath/storagePath，URL = domain/storagePath（统一正斜杠）
public class LocalStorage implements FileStorage {

  private static final Logger log = LoggerFactory.getLogger(LocalStorage.class);
  private final StorageConfig config;

  public LocalStorage(StorageConfig config) {
    this.config = config;
  }

  @Override
  public String upload(String storagePath, byte[] content, String mime) {
    Path full = resolve(storagePath);
    try {
      Files.createDirectories(full.getParent());
      Files.write(full, content);
    } catch (IOException e) {
      // 落盘失败必须打印完整堆栈
      log.error("save file failed", e);
      throw new ApiException("保存文件失败");
    }
    return buildUrl(storagePath);
  }

  @Override
  public void delete(String storagePath) {
    try {
      Files.deleteIfExists(resolve(storagePath));
    } catch (IOException e) {
      // 删除失败仅记录，不影响记录删除（对齐 NestJS delete().catch）
      log.warn("delete file failed", e);
    }
  }

  @Override
  public byte[] getContent(String storagePath) {
    try {
      return Files.readAllBytes(resolve(storagePath));
    } catch (IOException e) {
      log.error("read file failed", e);
      throw new ApiException("读取文件失败");
    }
  }

  // 拼接磁盘绝对路径：basePath + storagePath
  private Path resolve(String storagePath) {
    String base = config.getBasePath() == null ? "" : config.getBasePath();
    return Paths.get(base, storagePath);
  }

  // 拼接访问 URL：domain/storagePath（去 domain 末尾斜杠，统一正斜杠）
  private String buildUrl(String storagePath) {
    String domain = config.getDomain() == null ? "" : config.getDomain().replaceAll("/+$", "");
    return (domain + "/" + storagePath).replace('\\', '/');
  }
}
