#include "modules/system/NotifyController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules/system/NotifyService.h"

using namespace drogon;

namespace {
NotifyService notifyService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[notify] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}

// 从 body 的 ids 数组解析 long 列表
std::vector<long> bodyIds(const Json::Value& body) {
  std::vector<long> ids;
  if (body.isMember("ids") && body["ids"].isArray())
    for (const auto& v : body["ids"]) ids.push_back(v.asInt64());
  return ids;
}
}  // namespace

// ========== 模板管理 ==========

void NotifyController::templateList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:notify-template:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(notifyService.templateList(req->getParameter("name"), req->getParameter("code"),
                                                    req->getParameter("status"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notify.templateList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NotifyController::addTemplate(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:notify-template:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "name", lang);
    Validate::reqString(*body, "code", lang);
    Validate::reqString(*body, "content", lang);
    notifyService.addTemplate(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notify.addTemplate] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NotifyController::updateTemplate(const HttpRequestPtr& req,
                                      std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:notify-template:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    notifyService.updateTemplate(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notify.updateTemplate] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NotifyController::deleteTemplate(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                      std::string ids) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:notify-template:remove", lang);
    notifyService.deleteTemplate(DbUtil::parseIdList(ids));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notify.deleteTemplate] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NotifyController::templateOne(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                   std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:notify-template:query", lang);
    callback(Common::ok(notifyService.findTemplateById(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notify.templateOne] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NotifyController::sendTest(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:notify-template:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    std::string code = (*body).get("templateCode", "").asString();
    long userId = (*body).get("userId", 0).asInt64();
    Json::Value params = body->isMember("params") ? (*body)["params"] : Json::Value(Json::objectValue);
    notifyService.send(code, userId, params);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notify.sendTest] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== 我的消息（仅需登录）==========

void NotifyController::myList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    long userId = DbUtil::currentUserId(req);
    auto page = DbUtil::page(req);
    callback(Common::ok(notifyService.myList(userId, req->getParameter("readStatus"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notify.myList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NotifyController::unreadCount(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    long userId = DbUtil::currentUserId(req);
    callback(Common::ok(Json::Value(static_cast<Json::Int64>(notifyService.unreadCount(userId)))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notify.unreadCount] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NotifyController::read(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    long userId = DbUtil::currentUserId(req);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    notifyService.markRead(userId, bodyIds(*body));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notify.read] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NotifyController::readAll(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    long userId = DbUtil::currentUserId(req);
    notifyService.markAllRead(userId);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notify.readAll] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NotifyController::deleteMessage(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                     std::string ids) {
  std::string lang = Common::reqLang(req);
  try {
    long userId = DbUtil::currentUserId(req);
    notifyService.deleteMessage(userId, DbUtil::parseIdList(ids));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notify.deleteMessage] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
