// 文件服务 — raw SQL，单例。可插拔存储（local 完整，s3/ftp/sftp 未实现），主配置 master='1' 唯一
// 逐行对齐 NestJS FileService + server_php FileService
// 表名：file_config（存储配置）、file（文件记录，表名就是 file 不是 file_record）
// L1 缓存主配置（进程内），配置变更时清空。密钥子键出参打码 / 更新时打码值或留空保持原值

#pragma once

#include <json/json.h>

#include <mutex>
#include <optional>
#include <string>
#include <vector>

class FileService {
 public:
  static FileService& instance();

  struct UploadFile {
    std::string originalName;
    std::string content;
    std::string mime;
    long size = 0;
  };

  // 上传：走主配置，按 日期/UUID.ext 生成 key，落存储 + 记录，返回 { id, name, url, size }
  Json::Value upload(const UploadFile& file);
  // 下载内容：按 id 取记录 → 取存储配置 → 读字节。out 写入文件名/类型/内容
  void getContent(long id, std::string& name, std::string& type, std::string& content);
  // 文件分页：name LIKE，order id DESC
  Json::Value fileList(const std::string& name, long skip, long take);
  // 删除文件：先按各自配置删存储，再 WHERE id IN 删记录
  void deleteFile(const std::vector<long>& ids);

  // ===== 存储配置 =====
  void addConfig(const Json::Value& dto);
  void updateConfig(const Json::Value& dto);
  void setMaster(long id);
  void deleteConfig(const std::vector<long>& ids);
  // 配置分页：name LIKE，order create_time ASC，密钥子键出参打码
  Json::Value configList(const std::string& name, long skip, long take);

 private:
  FileService() = default;
  std::mutex masterMutex_;
  bool masterCached_ = false;
  Json::Value masterCache_;  // 主配置缓存行（含解析后的 config 对象）

  // 取主配置：L1 → DB（master='1' LIMIT 1）；无主配置抛错
  Json::Value getMasterConfig();
  void clearMasterCache();
};
