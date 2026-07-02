// 文件存储抽象 — 对齐 NestJS shared/file_storage.ts FileStorage / server_php Storage
// local：本地磁盘（完整实现）。s3/ftp/sftp 需额外 SDK 依赖，本后端暂未引入，调用时抛错（见 knownGaps）
// 主配置在 init.sql 默认 local，本地存储覆盖默认开发/部署路径

#pragma once

#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include "common/Env.h"
#include "common/I18nCatalog.h"

namespace fs = std::filesystem;

class FileStorage {
 public:
  virtual ~FileStorage() = default;
  // 写入并返回访问 URL
  virtual std::string upload(const std::string& storagePath, const std::string& content, const std::string& mime) = 0;
  virtual void remove(const std::string& storagePath) = 0;
  virtual std::string getContent(const std::string& storagePath) = 0;
};

// 本地磁盘存储。WSL/NTFS 多端共享卷：mkdir/写文件后 0777（让各后端 worker 都能读写）
// basePath 缺省回退 Env::uploadPath()（共享上传目录），保证多端读写同一物理目录
class LocalStorage : public FileStorage {
 public:
  explicit LocalStorage(const Json::Value& config) {
    std::string bp = config.isMember("basePath") && !config["basePath"].isNull() ? config["basePath"].asString() : "";
    basePath_ = bp.empty() ? Env::get().uploadPath : bp;
    domain_ = config.isMember("domain") && !config["domain"].isNull() ? config["domain"].asString() : "";
  }

  std::string upload(const std::string& storagePath, const std::string& content, const std::string&) override {
    fs::path full = joinLocal(basePath_, storagePath);
    std::error_code ec;
    fs::create_directories(full.parent_path(), ec);
    fs::permissions(full.parent_path(), fs::perms::all, fs::perm_options::replace, ec);
    std::ofstream ofs(full, std::ios::binary | std::ios::trunc);
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    ofs.close();
    fs::permissions(full, fs::perms::all, fs::perm_options::replace, ec);
    // domain + '/' + storagePath（反斜杠转 '/'）
    std::string url = domain_ + "/" + storagePath;
    for (char& c : url)
      if (c == '\\') c = '/';
    return url;
  }

  void remove(const std::string& storagePath) override {
    std::error_code ec;
    fs::path full = joinLocal(basePath_, storagePath);
    // 删除失败吞掉（文件已不在也算正常，对齐 NestJS catch(console.error)）
    if (fs::is_regular_file(full, ec) && !fs::remove(full, ec)) {
      std::cerr << "[infra/file] local delete failed: " << full.string() << '\n';
    }
  }

  std::string getContent(const std::string& storagePath) override {
    fs::path full = joinLocal(basePath_, storagePath);
    std::ifstream ifs(full, std::ios::binary);
    if (!ifs) throw ApiException("文件不存在", 500);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
  }

 private:
  std::string basePath_;
  std::string domain_;
  static fs::path joinLocal(const std::string& basePath, const std::string& storagePath) {
    if (basePath.empty()) return fs::path(storagePath);
    return fs::path(basePath) / storagePath;
  }
};

// 未实现的远程存储（s3/ftp/sftp）：本后端未引入对应 SDK，调用时显式报错
class UnsupportedStorage : public FileStorage {
 public:
  explicit UnsupportedStorage(std::string type) : type_(std::move(type)) {}
  std::string upload(const std::string&, const std::string&, const std::string&) override { fail(); return ""; }
  void remove(const std::string&) override { fail(); }
  std::string getContent(const std::string&) override { fail(); return ""; }

 private:
  std::string type_;
  [[noreturn]] void fail() { throw ApiException("当前后端暂不支持该存储类型: " + type_, 500); }
};

// 按存储类型创建策略实例（默认 local）
inline std::unique_ptr<FileStorage> createStorage(const std::string& storage, const Json::Value& config) {
  if (storage == "s3" || storage == "ftp" || storage == "sftp") return std::make_unique<UnsupportedStorage>(storage);
  return std::make_unique<LocalStorage>(config);
}
