package com.qadmin.modules.infra.file.storage;

// 文件存储抽象（对齐 NestJS storage/file_storage.ts FileStorage）
// local：本地磁盘；s3：S3 兼容（AWS S3/MinIO/OSS/COS 等）；ftp/sftp：远程文件服务器
public interface FileStorage {

  // 上传内容到 storagePath，返回对外访问 URL
  String upload(String storagePath, byte[] content, String mime);

  // 删除 storagePath 对应内容
  void delete(String storagePath);

  // 读取 storagePath 对应内容
  byte[] getContent(String storagePath);
}
