package com.qadmin.modules.infra.file.storage;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.util.Properties;

import com.jcraft.jsch.ChannelSftp;
import com.jcraft.jsch.JSch;
import com.jcraft.jsch.Session;
import com.jcraft.jsch.SftpException;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import com.qadmin.common.ApiException;

// SFTP 存储（对齐 NestJS storage/file_storage.ts SftpStorage，依赖 jsch）
// 每次操作开/关一个连接；port 默认 22
// host key 校验：配了 knownHosts 或 strictHostKey=true 则严格校验（防中间人）；都没配时跳过校验但 warn 提醒
public class SftpStorage implements FileStorage {

  private static final Logger log = LoggerFactory.getLogger(SftpStorage.class);

  private final StorageConfig config;

  public SftpStorage(StorageConfig config) {
    this.config = config;
  }

  @FunctionalInterface
  private interface SftpAction<T> {
    T run(ChannelSftp channel) throws SftpException;
  }

  // 开 session+channel 执行 action，finally 断开
  private <T> T run(SftpAction<T> action) {
    Session session = null;
    ChannelSftp channel = null;
    try {
      int port = config.getPort() == null ? 22 : config.getPort();
      JSch jsch = new JSch();
      Properties sshConfig = new Properties();
      // host key 校验默认安全(fail-closed)，防中间人劫持到伪造 SFTP 端点：
      // 1) 配了 knownHosts(或 strictHostKey=true) → 严格校验
      // 2) 未配但显式 insecureSkipHostKeyCheck=true → 跳过校验(不安全，warn)
      // 3) 都没配 → 直接拒连(不再静默 no)，逼配置方做明确选择
      String knownHosts = config.getKnownHosts();
      boolean wantStrict = Boolean.TRUE.equals(config.getStrictHostKey()) || (knownHosts != null && !knownHosts.isBlank());
      boolean explicitInsecure = Boolean.TRUE.equals(config.getInsecureSkipHostKeyCheck());
      if (wantStrict) {
        if (knownHosts == null || knownHosts.isBlank()) {
          throw new ApiException("SFTP 开启 host key 校验时必须配置 knownHosts 文件路径");
        }
        jsch.setKnownHosts(knownHosts);
        sshConfig.put("StrictHostKeyChecking", "yes");
      } else if (explicitInsecure) {
        // 显式选择跳过校验：存在中间人风险，记 warn
        sshConfig.put("StrictHostKeyChecking", "no");
        log.warn("[SFTP] host={} 已显式跳过 host key 校验(insecureSkipHostKeyCheck=true)，存在中间人风险，仅限内网/自担风险使用", config.getHost());
      } else {
        // 默认 fail-closed：未配 knownHosts 又未显式声明跳过 → 拒连，避免存量/默认配置静默暴露 MITM
        throw new ApiException("SFTP 未配置 host key 校验：请配置 knownHosts 启用校验；如确需跳过请显式设 insecureSkipHostKeyCheck=true（不安全）");
      }
      session = jsch.getSession(config.getUsername(), config.getHost(), port);
      session.setPassword(config.getPassword());
      session.setConfig(sshConfig);
      session.connect();
      channel = (ChannelSftp) session.openChannel("sftp");
      channel.connect();
      return action.run(channel);
    } catch (ApiException e) {
      // 配置门禁(未配 host key 校验/显式不安全声明缺失)等业务异常原样抛出，
      // 不被下面的通用 catch 吞掉改写成"SFTP 操作失败"，保留明确原因供调用方区分配置缺失 vs 网络故障
      throw e;
    } catch (Exception e) {
      log.error("[SFTP] 操作失败 host={}", config.getHost(), e);
      throw new ApiException("SFTP 操作失败");
    } finally {
      if (channel != null) channel.disconnect();
      if (session != null) session.disconnect();
    }
  }

  @Override
  public String upload(String storagePath, byte[] content, String mime) {
    return run(channel -> {
      String remote = RemotePath.join(config.getBasePath(), storagePath);
      ensureDir(channel, RemotePath.dirname(remote));
      channel.put(new ByteArrayInputStream(content), remote);
      return RemotePath.url(config, storagePath);
    });
  }

  @Override
  public void delete(String storagePath) {
    run(channel -> {
      channel.rm(RemotePath.join(config.getBasePath(), storagePath));
      return null;
    });
  }

  @Override
  public byte[] getContent(String storagePath) {
    return run(channel -> {
      ByteArrayOutputStream out = new ByteArrayOutputStream();
      channel.get(RemotePath.join(config.getBasePath(), storagePath), out);
      return out.toByteArray();
    });
  }

  // 逐级创建目录（对齐 NestJS sftp.mkdir(dir, true)）；已存在则跳过
  private void ensureDir(ChannelSftp channel, String dir) throws SftpException {
    if (dir.isEmpty()) return;
    String[] segments = dir.split("/");
    StringBuilder path = new StringBuilder();
    for (String segment : segments) {
      if (segment.isEmpty()) continue;
      path.append('/').append(segment);
      String current = path.toString();
      try {
        channel.stat(current);
      } catch (SftpException e) {
        channel.mkdir(current);
      }
    }
  }
}
