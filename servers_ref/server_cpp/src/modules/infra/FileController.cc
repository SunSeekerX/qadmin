#include "modules/infra/FileController.h"

#include <drogon/HttpResponse.h>
#include <drogon/MultiPart.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <set>
#include <string>

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules/infra/FileService.h"
#include "modules/infra/MimeUtil.h"

using namespace drogon;

namespace {
constexpr long kMaxFileSize = 20 * 1024 * 1024;  // 20MB（对齐 NestJS UPLOAD_MAX_FILE_SIZE）

// 通用上传白名单：图片 + 常见文档；显式挡 .html/.svg/.js/可执行（同源静态托管下可被利用做 XSS/钓鱼）
const std::set<std::string>& allowedExts() {
  static const std::set<std::string> kExts = {"jpg",  "jpeg", "png",  "gif", "webp", "bmp", "ico", "pdf",
                                              "doc",  "docx", "xls",  "xlsx", "ppt", "pptx", "csv", "txt", "zip"};
  return kExts;
}

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[file] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}

// 取扩展名（小写，不含点）；无扩展名返回空
std::string lowerExt(const std::string& name) {
  size_t slash = name.find_last_of("/\\");
  std::string base = slash == std::string::npos ? name : name.substr(slash + 1);
  size_t dot = base.find_last_of('.');
  if (dot == std::string::npos || dot == 0) return "";
  std::string ext = base.substr(dot + 1);
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
  return ext;
}

// 复刻 JS encodeURIComponent：不转义 A-Za-z0-9 与 - _ . ! ~ * ' ( )
std::string encodeUriComponent(const std::string& str) {
  static const std::string unreserved = "-_.!~*'()";
  std::string out;
  char buf[4];
  for (unsigned char c : str) {
    if (std::isalnum(c) || unreserved.find(static_cast<char>(c)) != std::string::npos) {
      out.push_back(static_cast<char>(c));
    } else {
      std::snprintf(buf, sizeof(buf), "%%%02X", c);
      out += buf;
    }
  }
  return out;
}

std::vector<long> parseIds(const std::string& csv, const std::string& lang) {
  // 每段须为数字（对齐 ParseArrayPipe），非数字 → 400
  std::vector<long> ids;
  size_t start = 0;
  while (start <= csv.size()) {
    size_t comma = csv.find(',', start);
    std::string seg = csv.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
    if (!seg.empty()) {
      try {
        ids.push_back(std::stol(seg));
      } catch (const std::exception& e) {
        std::cerr << "[file.parseIds] " << e.what() << '\n';
        throw ApiException(I18n::t("common.validation_failed", lang), 400);
      }
    }
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  return ids;
}
}  // namespace

// 上传文件：JWT + infra:file:add。响应 { id, name, url, size }
void FileController::upload(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "infra:file:add", lang);
    Common::guardUploadSize(req, kMaxFileSize);  // 解析前按 body 大小早拒，对齐 NestJS/Swift 边界限流
    MultiPartParser parser;
    if (parser.parse(req) != 0 || parser.getFiles().empty()) throw ApiException("未接收到上传文件", 500);
    const HttpFile& file = parser.getFiles()[0];
    std::string fileName = file.getFileName();
    // 扩展名白名单：非白名单一律拒绝（含无扩展名），防 XSS/钓鱼
    std::string ext = lowerExt(fileName);
    if (allowedExts().find(ext) == allowedExts().end()) {
      throw ApiException("不支持的上传文件类型: " + (ext.empty() ? std::string("无扩展名") : "." + ext), 400);
    }
    // 大小上限 20MB
    if (static_cast<long>(file.fileLength()) > kMaxFileSize) throw ApiException("上传文件超过大小限制(20MB)", 400);

    FileService::UploadFile uf;
    uf.originalName = fileName;
    uf.content = std::string(file.fileContent());
    uf.mime = MimeUtil::fromFileName(fileName);
    uf.size = static_cast<long>(file.fileLength());
    callback(Common::ok(FileService::instance().upload(uf)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[file.upload] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 下载文件：需登录 + infra:file:query（防匿名按自增 id 枚举 IDOR）。直接写字节，不走信封
void FileController::download(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                             std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "infra:file:query", lang);
    std::string name, type, content;
    FileService::instance().getContent(pathId(id, lang), name, type, content);
    auto resp = HttpResponse::newHttpResponse();
    resp->setStatusCode(k200OK);
    resp->setContentTypeString(type.empty() ? "application/octet-stream" : type);
    resp->addHeader("Content-Disposition", "attachment; filename=\"" + encodeUriComponent(name) + "\"");
    resp->setBody(std::move(content));
    callback(resp);
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[file.download] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void FileController::configList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "infra:file-config:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(FileService::instance().configList(req->getParameter("name"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[file.configList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void FileController::addConfig(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "infra:file-config:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "name", lang);
    Validate::reqString(*body, "storage", lang);
    Validate::isIn(*body, "storage", {"local", "s3", "ftp", "sftp"}, lang);
    Validate::reqObject(*body, "config", lang);
    FileService::instance().addConfig(*body);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[file.addConfig] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void FileController::updateConfig(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "infra:file-config:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    FileService::instance().updateConfig(*body);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[file.updateConfig] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void FileController::setMaster(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                              std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "infra:file-config:edit", lang);
    FileService::instance().setMaster(pathId(id, lang));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[file.setMaster] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void FileController::deleteConfig(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                 std::string ids) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "infra:file-config:remove", lang);
    FileService::instance().deleteConfig(parseIds(ids, lang));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[file.deleteConfig] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void FileController::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "infra:file:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(FileService::instance().fileList(req->getParameter("name"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[file.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void FileController::remove(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                           std::string ids) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "infra:file:remove", lang);
    FileService::instance().deleteFile(parseIds(ids, lang));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[file.remove] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
