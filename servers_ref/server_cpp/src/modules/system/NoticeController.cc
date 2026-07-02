#include "modules/system/NoticeController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules/system/NoticeService.h"

using namespace drogon;

namespace {
NoticeService noticeService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[notice] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}
}  // namespace

void NoticeController::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:notice:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(noticeService.list(req, req->getParameter("noticeTitle"), req->getParameter("createBy"),
                                            req->getParameter("noticeType"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notice.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NoticeController::add(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:notice:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "noticeTitle", lang);
    Validate::reqString(*body, "noticeType", lang);
    Validate::reqString(*body, "status", lang);
    Validate::length(*body, "noticeTitle", 0, 50, lang);  // @MaxLength(50)
    noticeService.addOrUpdate(req, *body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notice.add] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NoticeController::update(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:notice:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::length(*body, "noticeTitle", 0, 50, lang);  // @MaxLength(50)
    noticeService.addOrUpdate(req, *body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notice.update] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NoticeController::remove(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                              std::string noticeIds) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:notice:remove", lang);
    noticeService.remove(req, DbUtil::parseIdList(noticeIds));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notice.remove] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void NoticeController::one(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                           std::string noticeId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:notice:query", lang);
    callback(Common::ok(noticeService.findById(req, pathId(noticeId, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[notice.one] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
