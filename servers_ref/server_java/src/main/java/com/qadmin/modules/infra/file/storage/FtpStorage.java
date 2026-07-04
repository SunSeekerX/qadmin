package com.qadmin.modules.infra.file.storage;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;

import org.apache.commons.net.ftp.FTPClient;
import org.apache.commons.net.ftp.FTPReply;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import com.qadmin.common.ApiException;

// FTP 存储（对齐 NestJS storage/file_storage.ts FtpStorage，依赖 commons-net）
// 每次操作开/关一个连接，避免共享连接状态；port 默认 21
public class FtpStorage implements FileStorage {

  private static final Logger log = LoggerFactory.getLogger(FtpStorage.class);
  private final StorageConfig config;

  public FtpStorage(StorageConfig config) {
    this.config = config;
  }

  @FunctionalInterface
  private interface FtpAction<T> {
    T run(FTPClient client) throws IOException;
  }

  // 开连接执行 action，finally 断开（对齐 NestJS run()）
  private <T> T run(FtpAction<T> action) {
    FTPClient client = new FTPClient();
    try {
      int port = config.getPort() == null ? 21 : config.getPort();
      client.connect(config.getHost(), port);
      if (!FTPReply.isPositiveCompletion(client.getReplyCode())) {
        throw new ApiException("FTP 连接失败");
      }
      if (!client.login(config.getUsername(), config.getPassword())) {
        throw new ApiException("FTP 登录失败");
      }
      client.enterLocalPassiveMode();
      // separate transfer host 控制（对齐 NestJS allowSeparateTransferHost）：默认校验数据连接 host==控制 host(拒绝 FTP bounce/SSRF)，仅显式 true 放开
      client.setRemoteVerificationEnabled(!Boolean.TRUE.equals(config.getAllowSeparateTransferHost()));
      client.setFileType(FTPClient.BINARY_FILE_TYPE);
      return action.run(client);
    } catch (IOException e) {
      log.error("FTP operation failed", e);
      throw new ApiException("FTP 操作失败");
    } finally {
      disconnect(client);
    }
  }

  // 断开连接，失败仅记录（对齐 NestJS client.close()）
  private void disconnect(FTPClient client) {
    try {
      if (client.isConnected()) {
        client.logout();
        client.disconnect();
      }
    } catch (IOException e) {
      log.warn("FTP disconnect failed", e);
    }
  }

  @Override
  public String upload(String storagePath, byte[] content, String mime) {
    return run(client -> {
      String remote = RemotePath.join(config.getBasePath(), storagePath);
      ensureDir(client, RemotePath.dirname(remote));
      if (!client.storeFile(remote, new ByteArrayInputStream(content))) {
        throw new ApiException("FTP 上传失败");
      }
      return RemotePath.url(config, storagePath);
    });
  }

  @Override
  public void delete(String storagePath) {
    run(client -> {
      client.deleteFile(RemotePath.join(config.getBasePath(), storagePath));
      return null;
    });
  }

  @Override
  public byte[] getContent(String storagePath) {
    return run(client -> {
      ByteArrayOutputStream out = new ByteArrayOutputStream();
      if (!client.retrieveFile(RemotePath.join(config.getBasePath(), storagePath), out)) {
        throw new ApiException("读取文件失败");
      }
      return out.toByteArray();
    });
  }

  // 逐级创建并保证目录存在（对齐 NestJS client.ensureDir）
  private void ensureDir(FTPClient client, String dir) throws IOException {
    if (dir.isEmpty()) return;
    String[] segments = dir.split("/");
    StringBuilder path = new StringBuilder();
    for (String segment : segments) {
      if (segment.isEmpty()) continue;
      path.append('/').append(segment);
      String current = path.toString();
      if (!client.changeWorkingDirectory(current)) {
        client.makeDirectory(current);
      }
    }
  }
}
