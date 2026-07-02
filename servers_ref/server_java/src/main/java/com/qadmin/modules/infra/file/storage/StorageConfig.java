package com.qadmin.modules.infra.file.storage;

// 存储参数（对齐 NestJS storage/file_storage.ts StorageConfig），存进 file_config.config(JSON 列)
// local: basePath/domain；s3: endpoint/region/bucket/accessKey/secretKey/domain；ftp/sftp: host/port/username/password/basePath/domain
public class StorageConfig {

  private String basePath;
  private String domain;
  private String endpoint;
  private String region;
  private String bucket;
  private String accessKey;
  private String secretKey;
  private String host;
  private Integer port;
  private String username;
  private String password;
  // FTP：是否允许 separate transfer host（PASV 数据连接落到与控制连接不同主机/IP）；默认 false 拒绝(防 FTP bounce/SSRF)，对齐 NestJS basic-ftp v6 默认
  private Boolean allowSeparateTransferHost;
  // SFTP host key 校验：knownHosts=known_hosts 文件路径；strictHostKey=true 强制校验（需配 knownHosts）
  // 默认安全(fail-closed)：未配 knownHosts/strictHostKey 时直接拒连；
  // insecureSkipHostKeyCheck=true 才显式跳过校验（不安全，仅内网/自担风险用，启动 warn）
  private String knownHosts;
  private Boolean strictHostKey;
  private Boolean insecureSkipHostKeyCheck;

  public String getBasePath() { return basePath; }
  public void setBasePath(String v) { this.basePath = v; }

  public String getDomain() { return domain; }
  public void setDomain(String v) { this.domain = v; }

  public String getEndpoint() { return endpoint; }
  public void setEndpoint(String v) { this.endpoint = v; }

  public String getRegion() { return region; }
  public void setRegion(String v) { this.region = v; }

  public String getBucket() { return bucket; }
  public void setBucket(String v) { this.bucket = v; }

  public String getAccessKey() { return accessKey; }
  public void setAccessKey(String v) { this.accessKey = v; }

  public String getSecretKey() { return secretKey; }
  public void setSecretKey(String v) { this.secretKey = v; }

  public String getHost() { return host; }
  public void setHost(String v) { this.host = v; }

  public Integer getPort() { return port; }
  public void setPort(Integer v) { this.port = v; }

  public String getUsername() { return username; }
  public void setUsername(String v) { this.username = v; }

  public String getPassword() { return password; }
  public void setPassword(String v) { this.password = v; }

  public Boolean getAllowSeparateTransferHost() { return allowSeparateTransferHost; }
  public void setAllowSeparateTransferHost(Boolean v) { this.allowSeparateTransferHost = v; }

  public String getKnownHosts() { return knownHosts; }
  public void setKnownHosts(String v) { this.knownHosts = v; }

  public Boolean getStrictHostKey() { return strictHostKey; }
  public void setStrictHostKey(Boolean v) { this.strictHostKey = v; }

  public Boolean getInsecureSkipHostKeyCheck() { return insecureSkipHostKeyCheck; }
  public void setInsecureSkipHostKeyCheck(Boolean v) { this.insecureSkipHostKeyCheck = v; }
}
