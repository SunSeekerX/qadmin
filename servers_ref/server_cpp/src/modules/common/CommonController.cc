#include "modules/common/CommonController.h"

#include <drogon/HttpResponse.h>
#include <drogon/MultiPart.h>
#include <drogon/utils/Utilities.h>

#include <algorithm>
#include <cctype>
#include <ctime>
#include <set>
#include <string>

#include "common/Common.h"
#include "common/Env.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "modules/infra/FileStorage.h"
#include "modules/infra/MimeUtil.h"

using namespace drogon;

namespace {
constexpr long kMaxFileSize = 20 * 1024 * 1024;

const std::set<std::string>& allowedExts() {
  static const std::set<std::string> kExts = {"jpg",  "jpeg", "png",  "gif", "webp", "bmp", "ico", "pdf",
                                              "doc",  "docx", "xls",  "xlsx", "ppt", "pptx", "csv", "txt", "zip"};
  return kExts;
}

std::string lowerExtKeepDot(const std::string& name) {
  size_t slash = name.find_last_of("/\\");
  std::string base = slash == std::string::npos ? name : name.substr(slash + 1);
  size_t dot = base.find_last_of('.');
  if (dot == std::string::npos || dot == 0) return "";
  return base.substr(dot);
}

std::string lowerExt(const std::string& name) {
  std::string ext = lowerExtKeepDot(name);
  if (ext.empty()) return "";
  ext = ext.substr(1);
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
  return ext;
}

std::string datePrefix() {
  auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
#if defined(_WIN32)
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char buf[16];
  std::strftime(buf, sizeof(buf), "%Y/%m/%d", &tm);
  return buf;
}

// 落盘到 uploadPath，按 日期/UUID 生成 key，返回 /upload 前缀路径（对齐 NestJS saveLocalUpload）
std::string saveLocalUpload(const HttpFile& file) {
  std::string fileName = file.getFileName();
  std::string mime = MimeUtil::fromFileName(fileName);
  std::string ext = lowerExtKeepDot(fileName);
  // 无后缀时按 mimetype 兜底（如裁剪 Blob）
  if (ext.empty()) {
    size_t slash = mime.find('/');
    if (slash != std::string::npos) {
      std::string subtype = mime.substr(slash + 1);
      size_t plus = subtype.find('+');
      if (plus != std::string::npos) subtype = subtype.substr(0, plus);
      if (!subtype.empty()) ext = "." + subtype;
    }
  }
  std::string storagePath = datePrefix() + "/" + drogon::utils::getUuid() + ext;
  Json::Value config(Json::objectValue);
  config["basePath"] = Env::get().uploadPath;
  config["domain"] = "/upload";
  return LocalStorage(config).upload(storagePath, std::string(file.fileContent()), mime);
}

void validateFile(const HttpFile& file, const std::string&) {
  std::string ext = lowerExt(file.getFileName());
  if (allowedExts().find(ext) == allowedExts().end()) {
    throw ApiException("不支持的上传文件类型: " + (ext.empty() ? std::string("无扩展名") : "." + ext), 400);
  }
  if (static_cast<long>(file.fileLength()) > kMaxFileSize) throw ApiException("上传文件超过大小限制(20MB)", 400);
}

Json::Value fileResult(const HttpFile& file, const std::string& fileName) {
  Json::Value o(Json::objectValue);
  o["fileName"] = fileName;
  o["originalname"] = file.getFileName();
  o["mimetype"] = MimeUtil::fromFileName(file.getFileName());
  o["size"] = static_cast<Json::Int64>(file.fileLength());
  return o;
}
}  // namespace

void CommonController::upload(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Common::guardUploadSize(req, kMaxFileSize);  // 解析前按 body 大小早拒，对齐 NestJS/Swift 边界限流
    MultiPartParser parser;
    if (parser.parse(req) != 0 || parser.getFiles().empty()) throw ApiException("未接收到上传文件", 500);
    const HttpFile& file = parser.getFiles()[0];
    validateFile(file, lang);
    std::string fileName = saveLocalUpload(file);
    callback(Common::ok(fileResult(file, fileName)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[common.upload] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void CommonController::uploads(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Common::guardUploadSize(req, kMaxFileSize * 20);  // 多文件最多 20 个，整体上限 20×20MB
    MultiPartParser parser;
    if (parser.parse(req) != 0 || parser.getFiles().empty()) throw ApiException("未接收到上传文件", 500);
    Json::Value arr(Json::arrayValue);
    const auto& files = parser.getFiles();
    if (files.size() > 20) throw ApiException("一次最多上传 20 个文件", 400);
    for (const auto& file : files) {
      validateFile(file, lang);
      std::string fileName = saveLocalUpload(file);
      arr.append(fileResult(file, fileName));
    }
    callback(Common::ok(arr));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[common.uploads] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
