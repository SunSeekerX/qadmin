#include "modules/system/SensitiveWordController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules/system/SensitiveWordService.h"

using namespace drogon;

namespace {
long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[sensitiveWord] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}
}  // namespace

void SensitiveWordController::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sensitive-word:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(SensitiveWordService::instance().list(req->getParameter("word"), req->getParameter("status"),
                                                              page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sensitiveWord.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 文本检测：对齐 NestJS test，仅需登录（无权限串），返回 { valid, words, replaced }
void SensitiveWordController::test(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    std::string text = (*body).get("text", "").asString();
    auto& svc = SensitiveWordService::instance();
    auto words = svc.validate(text);
    Json::Value data(Json::objectValue);
    data["valid"] = words.empty();
    Json::Value wordsArr(Json::arrayValue);
    for (const auto& w : words) wordsArr.append(w);
    data["words"] = wordsArr;
    data["replaced"] = svc.replace(text);
    callback(Common::ok(data));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sensitiveWord.test] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SensitiveWordController::add(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sensitive-word:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "word", lang);
    Validate::length(*body, "word", 0, 64, lang);  // @MaxLength(64)
    SensitiveWordService::instance().add(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sensitiveWord.add] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SensitiveWordController::update(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sensitive-word:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::length(*body, "word", 0, 64, lang);  // @MaxLength(64)
    SensitiveWordService::instance().update(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sensitiveWord.update] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SensitiveWordController::remove(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                     std::string ids) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sensitive-word:remove", lang);
    SensitiveWordService::instance().remove(DbUtil::parseIdList(ids));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sensitiveWord.remove] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SensitiveWordController::one(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                  std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sensitive-word:query", lang);
    callback(Common::ok(SensitiveWordService::instance().findById(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sensitiveWord.one] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
