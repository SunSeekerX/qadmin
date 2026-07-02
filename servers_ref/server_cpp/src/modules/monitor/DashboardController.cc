#include "modules/monitor/DashboardController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "modules/monitor/DashboardService.h"

using namespace drogon;

void DashboardController::getAll(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:dashboard:query", lang);
    callback(Common::ok(DashboardService::getAll()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dashboard.getAll] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
