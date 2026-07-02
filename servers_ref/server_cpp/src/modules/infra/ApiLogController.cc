#include "modules/infra/ApiLogController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "modules/infra/ApiLogService.h"
#include "common/Authz.h"
#include "common/DbUtil.h"

using namespace drogon;

namespace {
long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[apiLog] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}
}  // namespace

void ApiLogController::accessList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "infra:api-access-log:query", lang);
    auto page = DbUtil::page(req);
    long userId = 0;
    std::string uid = req->getParameter("userId");
    if (!uid.empty()) {
      try {
        userId = std::stol(uid);
      } catch (const std::exception& e) {
        std::cerr << "[apiLog.accessList] bad userId: " << e.what() << '\n';
      }
    }
    // 时间范围：前端 params[beginTime]/params[endTime]
    std::string beginTime = req->getParameter("params[beginTime]");
    std::string endTime = req->getParameter("params[endTime]");
    callback(Common::ok(ApiLogService::instance().accessList(req->getParameter("requestUrl"), userId, beginTime,
                                                             endTime, page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[apiLog.accessList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ApiLogController::errorList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "infra:api-error-log:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(ApiLogService::instance().errorList(req->getParameter("requestUrl"),
                                                           req->getParameter("processStatus"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[apiLog.errorList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ApiLogController::cleanAccess(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "infra:api-access-log:remove", lang);
    ApiLogService::instance().cleanAccess();
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[apiLog.cleanAccess] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 更新错误日志处理状态：id 路由参数，status 走 query（前端 params:{status}）
void ApiLogController::process(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                               std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "infra:api-error-log:edit", lang);
    // status 无白名单校验，按 NestJS 原样写入（faithful port）
    ApiLogService::instance().updateErrorProcess(pathId(id, lang), req->getParameter("status"));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[apiLog.process] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
