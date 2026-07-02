#include "modules/monitor/MonServerController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "modules/monitor/ServerService.h"

using namespace drogon;

void MonServerController::data(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:server:query", lang);
    callback(Common::ok(ServerService::getServerInfo()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[server.data] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
