#include "modules/monitor/DiagnosticsController.h"

#include <algorithm>

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "modules/monitor/DiagProfileBus.h"
#include "modules/monitor/DiagnosticsService.h"

using namespace drogon;

namespace {
int clampParam(const HttpRequestPtr& req, const std::string& name, int def, int lo, int hi) {
  std::string v = req->getParameter(name);
  int n = def;
  if (!v.empty()) {
    try {
      n = std::stoi(v);
    } catch (...) {
      n = def;
    }
  }
  return std::min(hi, std::max(lo, n));
}
}  // namespace

void DiagnosticsController::cpuProfile(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:diagnostics:list", lang);
    Authz::checkRole(req, "admin", lang);
    int sec = clampParam(req, "seconds", 10, 1, 60);
    int top = clampParam(req, "top", 30, 1, 200);
    bool raw = req->getParameter("format") == "raw";
    callback(Common::ok(DiagProfileBus::instance().dispatch(req->getParameter("worker"), sec, top, raw)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[diagnostics.cpuProfile] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DiagnosticsController::listWorkers(const HttpRequestPtr& req,
                                        std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:diagnostics:list", lang);
    Authz::checkRole(req, "admin", lang);
    callback(Common::ok(DiagProfileBus::instance().listWorkers()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[diagnostics.listWorkers] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DiagnosticsController::realtime(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:diagnostics:list", lang);
    Authz::checkRole(req, "admin", lang);
    callback(Common::ok(DiagnosticsService::getRealtimeStats()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[diagnostics.realtime] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DiagnosticsController::report(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:diagnostics:list", lang);
    Authz::checkRole(req, "admin", lang);
    callback(Common::ok(DiagnosticsService::getAiReport()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[diagnostics.report] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DiagnosticsController::getDiagKey(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:diagnostics:list", lang);
    Authz::checkRole(req, "admin", lang);
    std::string key = DiagnosticsService::getDiagKey();
    Json::Value o(Json::objectValue);
    o["key"] = key.empty() ? Json::Value(Json::nullValue) : Json::Value(key);
    callback(Common::ok(o));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[diagnostics.getDiagKey] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DiagnosticsController::regenerateDiagKey(const HttpRequestPtr& req,
                                              std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:diagnostics:list", lang);
    Authz::checkRole(req, "admin", lang);
    Json::Value o(Json::objectValue);
    o["key"] = DiagnosticsService::regenerateDiagKey();
    callback(Common::ok(o));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[diagnostics.regenerateDiagKey] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
