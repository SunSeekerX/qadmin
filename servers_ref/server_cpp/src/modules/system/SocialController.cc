#include "modules/system/SocialController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "modules/login/AuthService.h"
#include "common/DbUtil.h"
#include "modules/system/SocialService.h"

using namespace drogon;

namespace {
SocialService socialService;
AuthService authService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[social] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}
}  // namespace

void SocialController::authorizeUrl(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    std::string url = socialService.buildAuthorizeUrl(req->getParameter("type"), req->getParameter("redirectUri"),
                                                      req->getParameter("state"));
    callback(Common::ok(Json::Value(url)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[social.authorizeUrl] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SocialController::login(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    std::string type = (*body).get("type", "").asString();
    std::string code = (*body).get("code", "").asString();
    std::string redirectUri = (*body).get("redirectUri", "").asString();
    auto userId = socialService.resolveLoginUser(type, code, redirectUri);
    if (!userId) {
      // 未绑定：返回 { bound:false }，前端引导账号密码绑定
      Json::Value data(Json::objectValue);
      data["bound"] = false;
      callback(Common::ok(data));
      return;
    }
    callback(Common::ok(authService.issueTokenForUserId(req, *userId)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[social.login] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SocialController::bind(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    std::string type = (*body).get("type", "").asString();
    std::string code = (*body).get("code", "").asString();
    std::string redirectUri = (*body).get("redirectUri", "").asString();
    socialService.bind(DbUtil::currentUserId(req), type, code, redirectUri);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[social.bind] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SocialController::myBinds(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    callback(Common::ok(socialService.myBinds(DbUtil::currentUserId(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[social.myBinds] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SocialController::unbind(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                              std::string type) {
  std::string lang = Common::reqLang(req);
  try {
    socialService.unbind(DbUtil::currentUserId(req), type);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[social.unbind] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== 客户端配置 ==========

void SocialController::clientList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:social-client:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(
        socialService.clientList(req->getParameter("name"), req->getParameter("status"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[social.clientList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SocialController::addClient(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:social-client:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "type", lang);
    Validate::reqString(*body, "clientId", lang);
    Validate::reqString(*body, "clientSecret", lang);
    Validate::reqString(*body, "authorizeUrl", lang);
    Validate::reqString(*body, "tokenUrl", lang);
    Validate::reqString(*body, "userInfoUrl", lang);
    socialService.addClient(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[social.addClient] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SocialController::updateClient(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:social-client:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    socialService.updateClient(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[social.updateClient] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SocialController::deleteClient(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                    std::string ids) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:social-client:remove", lang);
    socialService.deleteClient(DbUtil::parseIdList(ids));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[social.deleteClient] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SocialController::clientOne(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                 std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:social-client:query", lang);
    callback(Common::ok(socialService.findClientById(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[social.clientOne] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
