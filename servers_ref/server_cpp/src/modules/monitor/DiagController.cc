#include "modules/monitor/DiagController.h"

#include <algorithm>

#include "common/Common.h"
#include "common/I18nCatalog.h"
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

void DiagController::index(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    DiagnosticsService::assertDiagKey(req->getHeader("x-diag-key"), lang);
    Json::Value root(Json::objectValue);
    root["service"] = "qadmin 系统性能诊断接口（C++/Drogon worker 进程内视角）";
    root["usage"] =
        "所有端点都在请求头带 X-Diag-Key:<诊断Key>。endpoints[].path 是相对本入口(index) URL 的同级端点名，"
        "把入口 URL 末段 index 替换成该 path 即为完整地址。多 worker 部署下响应中的 workerId 标识来源";
    Json::Value endpoints(Json::arrayValue);
    auto ep = [](const char* path, const char* desc) {
      Json::Value o(Json::objectValue);
      o["path"] = path;
      o["desc"] = desc;
      return o;
    };
    endpoints.append(ep("report", "综合诊断报告(JSON)：实时 CPU%、进程指标、Redis 慢查询。排查问题先看这个"));
    endpoints.append(ep("cpu-profile?seconds=10&top=30",
                        "CPU 采样：本端 cpp 不支持采样，可经 worker= 指定其他可采后端(nestjs/go/rust)"));
    endpoints.append(ep("realtime", "1 秒窗口实测：真实 CPU%、内存"));
    root["endpoints"] = endpoints;
    callback(Common::ok(root));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[diag.index] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DiagController::report(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    DiagnosticsService::assertDiagKey(req->getHeader("x-diag-key"), lang);
    callback(Common::ok(DiagnosticsService::getAiReport()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[diag.report] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DiagController::cpuProfile(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    DiagnosticsService::assertDiagKey(req->getHeader("x-diag-key"), lang);
    int sec = clampParam(req, "seconds", 10, 1, 60);
    int top = clampParam(req, "top", 30, 1, 200);
    bool raw = req->getParameter("format") == "raw";
    callback(Common::ok(DiagProfileBus::instance().dispatch(req->getParameter("worker"), sec, top, raw)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[diag.cpuProfile] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DiagController::realtime(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    DiagnosticsService::assertDiagKey(req->getHeader("x-diag-key"), lang);
    callback(Common::ok(DiagnosticsService::getRealtimeStats()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[diag.realtime] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
