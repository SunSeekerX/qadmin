#include "modules/system/PostController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules/common/ExcelHttp.h"
#include "modules/system/PostService.h"

using namespace drogon;

namespace {
PostService postService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[post] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}
}  // namespace

void PostController::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:post:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(postService.list(req, req->getParameter("postCode"), req->getParameter("postName"),
                                          req->getParameter("status"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[post.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 导出岗位列表 Excel（对齐 NestJS @Post('export')，无字典列）
void PostController::exportExcel(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:post:export", lang);
    Json::Value data = postService.list(req, req->getParameter("postCode"), req->getParameter("postName"),
                                        req->getParameter("status"), 0, 0);
    std::vector<Excel::Column> cols = {
        {"postId", "岗位ID", "", "", {}, "", "", false},
        {"postCode", "岗位编码", "", "", {}, "", "", false},
        {"postName", "岗位名称", "", "", {}, "", "", false},
        {"postSort", "显示顺序", "", "", {}, "", "", false},
    };
    callback(ExcelHttp::download(Excel::exportXlsx(cols, data["rows"]), "post.xlsx"));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[post.export] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void PostController::add(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:post:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "postCode", lang);
    Validate::reqString(*body, "postName", lang);
    // 防 XSS：postName 禁止含 <script（对齐 NestJS @Matches(/^(?!.*<script)/i)）
    static const std::regex kScriptRe("<script", std::regex::icase);
    Validate::forbidPattern(*body, "postName", kScriptRe, lang);
    Validate::reqNumber(*body, "postSort", lang);
    Validate::reqString(*body, "status", lang);
    Validate::length(*body, "postCode", 0, 64, lang);  // @MaxLength(64)
    Validate::length(*body, "postName", 0, 50, lang);  // @MaxLength(50)
    if (postService.existsByPostCode(req, (*body)["postCode"].asString()))
      throw ApiException(I18n::t("common.fail", lang), 500);  // 岗位编码已存在
    postService.addOrUpdate(req, *body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[post.add] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void PostController::update(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:post:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::length(*body, "postCode", 0, 64, lang);  // @MaxLength(64)
    Validate::length(*body, "postName", 0, 50, lang);  // @MaxLength(50)
    postService.addOrUpdate(req, *body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[post.update] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void PostController::remove(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                            std::string postIds) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:post:remove", lang);
    postService.remove(req, DbUtil::parseIdList(postIds));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[post.remove] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void PostController::one(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                         std::string postId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:post:query", lang);
    callback(Common::ok(postService.findById(req, pathId(postId, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[post.one] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
