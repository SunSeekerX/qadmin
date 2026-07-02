#include "modules/monitor/ResourceController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "modules/monitor/ResourceMonitorService.h"

using namespace drogon;

namespace {
int intParam(const HttpRequestPtr& req, const std::string& name, int def) {
  std::string v = req->getParameter(name);
  if (v.empty()) return def;
  try {
    return std::stoi(v);
  } catch (...) {
    return def;
  }
}
}  // namespace

void ResourceController::getTableSizes(const HttpRequestPtr& req,
                                       std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:resource:list", lang);
    callback(Common::ok(ResourceMonitorService::instance().getLatestTableSizes()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[resource.getTableSizes] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ResourceController::getTableSizeTrend(const HttpRequestPtr& req,
                                           std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:resource:list", lang);
    // tableName @IsNotEmpty；days @IsInt @Min(1)（对齐 NestJS DTO），非法查询参数校验失败
    std::string tableName = req->getParameter("tableName");
    if (tableName.empty()) throw I18n::bizError("VALIDATION_FAILED", lang);
    std::string daysStr = req->getParameter("days");
    int days = 7;
    if (!daysStr.empty()) {
      try {
        size_t pos = 0;
        days = std::stoi(daysStr, &pos);
        if (pos != daysStr.size()) throw std::invalid_argument("days");
      } catch (...) {
        throw I18n::bizError("VALIDATION_FAILED", lang);
      }
      if (days < 1) throw I18n::bizError("VALIDATION_FAILED", lang);
    }
    callback(Common::ok(ResourceMonitorService::instance().getTableSizeTrend(tableName, days)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[resource.getTableSizeTrend] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ResourceController::getRedisMemory(const HttpRequestPtr& req,
                                        std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:resource:list", lang);
    callback(Common::ok(ResourceMonitorService::instance().getLatestRedisMemory()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[resource.getRedisMemory] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ResourceController::getRedisMemoryHistory(const HttpRequestPtr& req,
                                               std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:resource:list", lang);
    callback(Common::ok(ResourceMonitorService::instance().getRedisMemoryHistory(intParam(req, "limit", 24))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[resource.getRedisMemoryHistory] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
