package com.qadmin.modules.infra.file.storage;

// 远程存储路径工具（对齐 NestJS storage/file_storage.ts 的 joinPosix/buildUrl）
// FTP/SFTP 共用：拼接 POSIX 远程路径与对外访问 URL
final class RemotePath {

  private RemotePath() {}

  // 拼接远程路径：basePath + storagePath（POSIX 正斜杠，去 base 尾斜杠与 rel 头斜杠）
  static String join(String basePath, String storagePath) {
    String base = (basePath == null ? "" : basePath).replaceAll("/+$", "");
    String rel = storagePath.replaceAll("^/+", "");
    return base.isEmpty() ? rel : base + "/" + rel;
  }

  // 拼接访问 URL：domain + / + storagePath（去 domain 尾斜杠）
  static String url(StorageConfig config, String storagePath) {
    String domain = (config.getDomain() == null ? "" : config.getDomain()).replaceAll("/+$", "");
    return domain + "/" + storagePath;
  }

  // POSIX dirname：取最后一个斜杠前的目录，无斜杠返回 ""
  static String dirname(String posixPath) {
    int idx = posixPath.lastIndexOf('/');
    return idx < 0 ? "" : posixPath.substring(0, idx);
  }

  // POSIX basename：取最后一个斜杠后的文件名
  static String basename(String posixPath) {
    int idx = posixPath.lastIndexOf('/');
    return idx < 0 ? posixPath : posixPath.substring(idx + 1);
  }
}
