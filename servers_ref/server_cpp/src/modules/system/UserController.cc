#include "modules/system/UserController.h"

#include <drogon/MultiPart.h>
#include <drogon/utils/Utilities.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <set>

#include "common/Common.h"
#include "common/Env.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules/common/ExcelHttp.h"
#include "modules/common/XlsxReader.h"
#include "modules/infra/FileStorage.h"
#include "modules/infra/MimeUtil.h"
#include "modules/system/UserService.h"
#include "modules/system/PostService.h"

using namespace drogon;

namespace {
UserService userService;
PostService postService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[user] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}

// 头像上传：落盘逻辑对齐 CommonController saveLocalUpload（日期/UUID key + LocalStorage + 白名单 + 20MB）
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

std::string saveLocalUpload(const HttpFile& file) {
  std::string fileName = file.getFileName();
  std::string mime = MimeUtil::fromFileName(fileName);
  std::string ext = lowerExtKeepDot(fileName);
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

void validateFile(const HttpFile& file) {
  std::string ext = lowerExt(file.getFileName());
  if (allowedExts().find(ext) == allowedExts().end())
    throw ApiException("不支持的上传文件类型: " + (ext.empty() ? std::string("无扩展名") : "." + ext), 400);
  if (static_cast<long>(file.fileLength()) > kMaxFileSize) throw ApiException("上传文件超过大小限制(20MB)", 400);
}
}  // namespace

void UserController::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:user:query", lang);
    // 数据权限：userAlias=user2（创建者，对齐 NestJS @DataScope({userAlias:'user2'})），deptAlias=dept 默认
    std::string scope = Authz::dataScope(req, "dept", "user2", lang);
    long deptId = 0;
    std::string deptStr = req->getParameter("deptId");
    if (!deptStr.empty()) try { deptId = std::stol(deptStr); } catch (...) { deptId = 0; }
    auto page = DbUtil::page(req);
    callback(Common::ok(userService.list(req, req->getParameter("userName"), req->getParameter("phonenumber"),
                                          req->getParameter("status"), deptId, scope, 0, false, page.skip,
                                          page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 导出用户列表 Excel（对齐 NestJS @Post('export')，数据权限 userAlias=user2 + status 字典 sys_normal_disable）
void UserController::exportExcel(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:user:export", lang);
    std::string scope = Authz::dataScope(req, "dept", "user2", lang);
    long deptId = 0;
    std::string deptStr = req->getParameter("deptId");
    if (!deptStr.empty()) try { deptId = std::stol(deptStr); } catch (...) { deptId = 0; }
    Json::Value data = userService.list(req, req->getParameter("userName"), req->getParameter("phonenumber"),
                                        req->getParameter("status"), deptId, scope, 0, false, 0, 0);
    std::vector<Excel::Column> cols = {
        {"userId", "用户Id", "", "", {}, "", "", false},
        {"userName", "用户账号", "", "", {}, "", "", false},
        {"nickName", "用户昵称", "", "", {}, "", "", false},
        {"phonenumber", "手机号码", "", "", {}, "", "", false},
        {"status", "帐号状态", "sys_normal_disable", "", {}, "", "", false},
    };
    callback(ExcelHttp::download(Excel::exportXlsx(cols, data["rows"], ExcelHttp::dictResolver()), "user.xlsx"));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.export] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 导入列配置（ALL|IMPORT 字段，对齐 NestJS SysUser @Excel）：propertyKey + 中文名 + 必填
namespace {
std::vector<Excel::Column> userImportCols() {
  return {
      {"userName", "用户账号", "", "", {}, "", "", true},
      {"nickName", "用户昵称", "", "", {}, "", "", true},
      {"phonenumber", "手机号码", "", "", {}, "", "", false},
      {"password", "密码", "", "", {}, "", "", true},
      {"status", "帐号状态", "", "", {}, "", "", false},
  };
}
}  // namespace

// 下载用户导入模板（对齐 NestJS @Post('importTemplate')）：两行 propertyKey + 中文名[必填]
void UserController::importTemplate(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:user:import", lang);
    callback(ExcelHttp::download(Excel::importTemplateXlsx(userImportCols()), "userTemplate.xlsx"));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.importTemplate] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 用户 Excel 导入（对齐 NestJS @Post('importData')）：解析 xlsx → 按首行 propertyKey 映射 → userService.insert
void UserController::importData(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:user:import", lang);
    Common::guardUploadSize(req, kMaxFileSize);  // 解析前按 body 大小早拒，对齐 NestJS/Swift 边界限流
    MultiPartParser parser;
    if (parser.parse(req) != 0) throw ApiException("未接收到上传文件", 400);
    // 仅接受 multipart 字段名为 'file' 的上传（对齐 NestJS FileInterceptor('file') / PHP $request->file('file')）；
    // 无该字段直接拒绝，不静默退回其它文件
    const HttpFile* picked = nullptr;
    for (const auto& f : parser.getFiles())
      if (f.getItemName() == "file") { picked = &f; break; }
    if (!picked) throw ApiException("未接收到上传文件", 400);
    const HttpFile& file = *picked;
    // 导入文件类型校验（对齐 NestJS excelImportFilter：放行 xlsx/xls/csv）
    // xlsx → ZIP 解析；xls → libxls(BIFF8) 解析；csv → 文本解析
    std::string ext = lowerExt(file.getFileName());
    if (ext != "xlsx" && ext != "xls" && ext != "csv") throw ApiException("仅支持 xlsx/xls/csv 文件", 400);
    std::vector<std::vector<std::string>> matrix;
    try {
      if (ext == "csv")
        matrix = XlsxReader::parseCsv(std::string(file.fileContent()));
      else if (ext == "xls")
        matrix = XlsxReader::parseXls(std::string(file.fileContent()));
      else
        matrix = XlsxReader::parse(std::string(file.fileContent()));
    } catch (const std::exception& e) {
      std::cerr << "[user.importData] 解析失败: " << e.what() << '\n';
      throw ApiException("文件格式错误", 500);
    }
    if (matrix.size() < 2) throw ApiException("文件格式错误", 500);
    // 校验首行表头与导入模板 propertyKey 完全一致（对齐 NestJS excel.service data[0]!==excelData[0]）。
    // 此校验同时挡住「自定义列/塞 deptId 等非导入字段」——非模板列一律拒绝，不会被写库
    const std::vector<std::string>& keys = matrix[0];
    {
      auto cols = userImportCols();
      bool ok = keys.size() == cols.size();
      for (size_t i = 0; ok && i < cols.size(); ++i)
        if (keys[i] != cols[i].propertyKey) ok = false;
      if (!ok) throw ApiException("文件格式错误", 500);
    }
    // 行0=propertyKey 表头，行1=中文名（跳过），行2+=数据（对齐 NestJS data.slice(2)）
    Json::Value rows(Json::arrayValue);
    for (size_t r = 2; r < matrix.size(); ++r) {
      const auto& line = matrix[r];
      if (line.empty()) continue;
      Json::Value obj(Json::objectValue);
      for (size_t c = 0; c < keys.size() && c < line.size(); ++c)
        if (!keys[c].empty()) obj[keys[c]] = line[c];
      rows.append(obj);
    }
    userService.insert(req, rows, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.importData] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void UserController::getPostAndRole(const HttpRequestPtr& req,
                                    std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, {"system:user:add", "system:user:edit"}, Authz::Logical::kOr, lang);
    Json::Value data(Json::objectValue);
    data["posts"] = postService.list(req, "", "", "", 0, 0)["rows"];  // 岗位下拉（空过滤取全部，对齐 NestJS postService.list().rows）
    data["roles"] = userService.listAllRoles(req);
    callback(Common::ok(data));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.getPostAndRole] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void UserController::authRole(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                             std::string userId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:user:edit", lang);
    callback(Common::ok(userService.authRole(req, pathId(userId, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.authRole] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void UserController::updateAuthRole(const HttpRequestPtr& req,
                                    std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:user:edit", lang);
    // userId + roleIds(逗号串) 在 query（对齐 NestJS @Query）
    long userId = pathId(req->getParameter("userId"), lang);
    auto roleIds = DbUtil::parseIdList(req->getParameter("roleIds"));
    userService.updateAuthRole(req, userId, roleIds, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.updateAuthRole] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void UserController::resetPwd(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:user:resetPwd", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    long userId = (*body)["userId"].asInt64();
    userService.resetPwd(req, userId, (*body)["password"].asString(), DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.resetPwd] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void UserController::changeStatus(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:user:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    long userId = (*body)["userId"].asInt64();
    userService.changeStatus(req, userId, (*body)["status"].asString(), DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.changeStatus] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void UserController::add(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:user:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "userName", lang);
    Validate::reqString(*body, "nickName", lang);
    Validate::reqString(*body, "password", lang);
    Validate::reqString(*body, "status", lang);
    Validate::reqArray(*body, "postIds", lang);
    Validate::reqArray(*body, "roleIds", lang);
    Validate::optNumericLike(*body, "deptId", lang);  // @Type(Number)+@IsNumber：'abc' 判失败
    userService.addUser(req, *body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.add] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void UserController::update(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:user:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    userService.updateUser(req, *body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.update] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void UserController::remove(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                           std::string userIds) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:user:remove", lang);
    userService.remove(req, DbUtil::parseIdList(userIds), DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.remove] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 个人中心：获取自己信息（仅登录，无权限串）→ {user, postGroup, roleGroup}
void UserController::getProfile(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    long userId = DbUtil::currentUserId(req);
    Json::Value user = userService.userAllInfo(req, userId);
    Json::Value data(Json::objectValue);
    data["user"] = user;
    // postGroup = posts.postName 用 '、' join；roleGroup = roles.roleName 用 '、' join
    std::string postGroup, roleGroup;
    if (user.isObject() && user.isMember("posts"))
      for (const auto& p : user["posts"]) postGroup += (postGroup.empty() ? "" : "、") + p["postName"].asString();
    if (user.isObject() && user.isMember("roles"))
      for (const auto& r : user["roles"]) roleGroup += (roleGroup.empty() ? "" : "、") + r["roleName"].asString();
    data["postGroup"] = postGroup;
    data["roleGroup"] = roleGroup;
    callback(Common::ok(data));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.getProfile] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 个人中心：更新自己信息（仅登录，无权限串）
void UserController::updateProfile(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    userService.updateProfile(req, *body, DbUtil::currentUserId(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.updateProfile] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 个人中心：改自己密码（仅登录）→ 校验旧密码 + hash 新密码 + version 强制重登
void UserController::updateSelfPwd(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    std::string userName = DbUtil::currentUserName(req);
    userService.updateSelfPwd(req, (*body)["oldPassword"].asString(), (*body)["newPassword"].asString(), userName);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.updateSelfPwd] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 个人中心：上传头像（仅登录）→ 落盘 + 更新当前用户 avatar → {imgUrl}
void UserController::uploadAvatar(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Common::guardUploadSize(req, kMaxFileSize);  // 解析前按 body 大小早拒，对齐 NestJS/Swift 边界限流
    MultiPartParser parser;
    if (parser.parse(req) != 0 || parser.getFiles().empty()) throw ApiException("未接收到上传文件", 500);
    const HttpFile& file = parser.getFiles()[0];
    validateFile(file);
    std::string url = saveLocalUpload(file);
    long userId = DbUtil::currentUserId(req);
    Json::Value patch(Json::objectValue);
    patch["avatar"] = url;
    userService.updateProfile(req, patch, userId);
    Json::Value out(Json::objectValue);
    out["imgUrl"] = url;
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.uploadAvatar] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void UserController::one(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                        std::string userId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:user:query", lang);
    long id = pathId(userId, lang);
    Json::Value user = userService.userAllInfo(req, id);
    Json::Value data(Json::objectValue);
    data["user"] = user;
    Json::Value postIds(Json::arrayValue), roleIds(Json::arrayValue);
    if (user.isObject()) {
      if (user.isMember("posts"))
        for (const auto& p : user["posts"]) postIds.append(p["postId"]);
      if (user.isMember("roles"))
        for (const auto& r : user["roles"]) roleIds.append(r["roleId"]);
    }
    data["postIds"] = postIds;
    data["roleIds"] = roleIds;
    data["posts"] = postService.list(req, "", "", "", 0, 0)["rows"];  // 岗位下拉（对齐 NestJS one().posts）
    data["roles"] = userService.listAllRoles(req);
    callback(Common::ok(data));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[user.one] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
