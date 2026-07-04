package com.qadmin.modules.infra.file.storage;

import java.net.URI;

import software.amazon.awssdk.auth.credentials.AwsBasicCredentials;
import software.amazon.awssdk.auth.credentials.StaticCredentialsProvider;
import software.amazon.awssdk.core.sync.RequestBody;
import software.amazon.awssdk.core.sync.ResponseTransformer;
import software.amazon.awssdk.regions.Region;
import software.amazon.awssdk.services.s3.S3Client;
import software.amazon.awssdk.services.s3.S3Configuration;
import software.amazon.awssdk.services.s3.model.DeleteObjectRequest;
import software.amazon.awssdk.services.s3.model.GetObjectRequest;
import software.amazon.awssdk.services.s3.model.PutObjectRequest;

import com.qadmin.common.ApiException;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

// S3 兼容存储（对齐 NestJS storage/file_storage.ts S3Storage）
// AWS SDK v2，pathStyleAccessEnabled=true 兼容 MinIO/阿里云 OSS/腾讯云 COS/七牛 等 S3 网关
// URL = domain（配了则用）或 endpoint/bucket，再 + / + storagePath
public class S3Storage implements FileStorage {

  private static final Logger log = LoggerFactory.getLogger(S3Storage.class);
  private final StorageConfig config;
  private final S3Client client;

  public S3Storage(StorageConfig config) {
    this.config = config;
    String region = config.getRegion() == null ? "us-east-1" : config.getRegion();
    this.client = S3Client.builder()
        .endpointOverride(URI.create(config.getEndpoint()))
        .region(Region.of(region))
        .credentialsProvider(StaticCredentialsProvider.create(
            AwsBasicCredentials.create(config.getAccessKey(), config.getSecretKey())))
        .serviceConfiguration(S3Configuration.builder().pathStyleAccessEnabled(true).build())
        .build();
  }

  @Override
  public String upload(String storagePath, byte[] content, String mime) {
    PutObjectRequest req = PutObjectRequest.builder()
        .bucket(config.getBucket())
        .key(storagePath)
        .contentType(mime)
        .build();
    client.putObject(req, RequestBody.fromBytes(content));
    String base = config.getDomain() != null ? config.getDomain() : config.getEndpoint() + "/" + config.getBucket();
    return base + "/" + storagePath;
  }

  @Override
  public void delete(String storagePath) {
    client.deleteObject(DeleteObjectRequest.builder().bucket(config.getBucket()).key(storagePath).build());
  }

  @Override
  public byte[] getContent(String storagePath) {
    try {
      GetObjectRequest req = GetObjectRequest.builder().bucket(config.getBucket()).key(storagePath).build();
      return client.getObject(req, ResponseTransformer.toBytes()).asByteArray();
    } catch (RuntimeException e) {
      log.error("read file failed", e);
      throw new ApiException("读取文件失败");
    }
  }
}
