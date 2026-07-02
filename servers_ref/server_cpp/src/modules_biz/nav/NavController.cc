#include "modules_biz/nav/NavController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules_biz/nav/NavService.h"

using namespace drogon;

namespace {
NavService navService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[nav] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}

// 批量删除 body：JSON 数组 [1,2,3] 或逗号分隔字符串
std::vector<long> parseIdBody(const HttpRequestPtr& req) {
  auto body = req->getJsonObject();
  if (body && body->isArray()) {
    std::vector<long> ids;
    for (const auto& v : *body)
      if (v.isIntegral()) ids.push_back(v.asInt64());
    return ids;
  }
  // 回退：原始 body 当逗号分隔字符串
  return DbUtil::parseIdList(std::string(req->getBody()));
}
}  // namespace

// ========== 公开：前端展示数据 ==========

void NavController::getNavData(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    callback(Common::ok(navService.getFullNavData()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.data] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== 分类 ==========

void NavController::getCategoriesPaging(const HttpRequestPtr& req,
                                        std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    auto page = DbUtil::page(req);
    callback(Common::ok(navService.getCategoriesPaging(page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.categories] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NavController::getCategoryById(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                    std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    callback(Common::ok(navService.getCategoryById(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.categoryById] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NavController::createCategory(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:nav:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "name", lang);
    Validate::length(*body, "name", 2, 50, lang);
    Validate::optNumber(*body, "sort", lang);
    callback(Common::ok(navService.createCategory(*body, DbUtil::currentUserName(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.createCategory] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NavController::updateCategory(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                   std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:nav:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    callback(Common::ok(navService.updateCategory(pathId(id, lang), *body, DbUtil::currentUserName(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.updateCategory] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NavController::deleteCategory(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                   std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:nav:remove", lang);
    navService.deleteCategory(pathId(id, lang));
    Json::Value out(Json::objectValue);
    out["success"] = true;
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.deleteCategory] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NavController::bulkDeleteCategories(const HttpRequestPtr& req,
                                         std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:nav:remove", lang);
    navService.deleteCategoryByIds(parseIdBody(req));
    Json::Value out(Json::objectValue);
    out["success"] = true;
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.bulkDeleteCategories] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== 网站 ==========

void NavController::getWebsites(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    callback(Common::ok(navService.getWebsites()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.websites] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NavController::getWebsiteById(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                   std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    callback(Common::ok(navService.getWebsiteById(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.websiteById] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NavController::getWebsitesByCategory(const HttpRequestPtr& req,
                                          std::function<void(const HttpResponsePtr&)>&& callback,
                                          std::string categoryId) {
  std::string lang = Common::reqLang(req);
  try {
    callback(Common::ok(navService.getWebsitesByCategory(pathId(categoryId, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.websitesByCategory] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NavController::getWebsitesByCategoryPaging(const HttpRequestPtr& req,
                                                std::function<void(const HttpResponsePtr&)>&& callback,
                                                std::string categoryId) {
  std::string lang = Common::reqLang(req);
  try {
    auto page = DbUtil::page(req);
    callback(Common::ok(navService.getWebsitesByCategoryPaging(pathId(categoryId, lang), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.websitesByCategoryPaging] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NavController::createWebsite(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:nav:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "name", lang);
    Validate::length(*body, "name", 2, 100, lang);
    Validate::reqString(*body, "url", lang);
    Validate::isUrl(*body, "url", lang);
    Validate::reqNumber(*body, "categoryId", lang);
    Validate::length(*body, "description", 2, 200, lang);
    Validate::length(*body, "color", 7, 7, lang);
    Validate::hexColor(*body, "color", lang);
    Validate::optNumber(*body, "sort", lang);
    callback(Common::ok(navService.createWebsite(*body, DbUtil::currentUserName(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.createWebsite] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NavController::updateWebsite(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                  std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:nav:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    callback(Common::ok(navService.updateWebsite(pathId(id, lang), *body, DbUtil::currentUserName(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.updateWebsite] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NavController::deleteWebsite(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                  std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:nav:remove", lang);
    navService.deleteWebsiteById(pathId(id, lang));
    Json::Value out(Json::objectValue);
    out["success"] = true;
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.deleteWebsite] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NavController::bulkDeleteWebsites(const HttpRequestPtr& req,
                                       std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:nav:remove", lang);
    navService.deleteWebsiteByIds(parseIdBody(req));
    Json::Value out(Json::objectValue);
    out["success"] = true;
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.bulkDeleteWebsites] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== 通用 ==========

void NavController::updateSort(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                               std::string type, std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:nav:edit", lang);
    auto body = req->getJsonObject();
    if (!body || !body->isMember("sort")) throw I18n::bizError("VALIDATION_FAILED", lang);
    // type=categories|websites → 内部 category|website
    std::string internalType = type == "categories" ? "category" : "website";
    navService.updateSort(internalType, pathId(id, lang), (*body)["sort"].asInt64());
    Json::Value out(Json::objectValue);
    out["success"] = true;
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.updateSort] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NavController::checkUrl(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    Json::Value out(Json::objectValue);
    out["success"] = navService.checkUrl(req->getParameter("url"));
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.checkUrl] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NavController::getFavicon(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    callback(Common::ok(Json::Value(navService.getFavicon(req->getParameter("url")))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[nav.getFavicon] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
