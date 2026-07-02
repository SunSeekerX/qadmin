#include "modules_biz/isay/IsayController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules_biz/isay/IsayService.h"

using namespace drogon;

namespace {
IsayService isayService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[isay] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}
}  // namespace

void IsayController::add(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:isay:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "content", lang);
    isayService.add(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[isay.add] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 公开：强制 status='0'，仅返回 id/content/createTime
void IsayController::publicList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    auto page = DbUtil::page(req);
    callback(Common::ok(isayService.publicList(req->getParameter("keyword"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[isay.public] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void IsayController::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:isay:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(isayService.list(req->getParameter("status"), req->getParameter("keyword"), page.skip,
                                         page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[isay.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void IsayController::one(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                         std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:isay:query", lang);
    callback(Common::ok(isayService.findById(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[isay.one] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void IsayController::update(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:isay:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    isayService.update(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[isay.update] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void IsayController::remove(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                            std::string ids) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:isay:remove", lang);
    isayService.remove(DbUtil::parseIdList(ids));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[isay.remove] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
