package com.qadmin.modules.infra.file.storage;

// 按存储类型创建策略实例（对齐 NestJS createStorage）。s3/ftp/sftp 兜底走 local
public final class StorageFactory {

  private StorageFactory() {}

  public static FileStorage create(String storage, StorageConfig config) {
    if ("s3".equals(storage)) return new S3Storage(config);
    if ("ftp".equals(storage)) return new FtpStorage(config);
    if ("sftp".equals(storage)) return new SftpStorage(config);
    return new LocalStorage(config);
  }
}
