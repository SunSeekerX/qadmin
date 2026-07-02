#include "modules/monitor/OnlineController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "modules/monitor/OnlineService.h"

using namespace drogon;

namespace {
OnlineService onlineService;
}  // namespace

void OnlineController::online(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:online:query", lang);
    callback(Common::ok(onlineService.online(req->getParameter("ipaddr"), req->getParameter("userName"))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[online.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void OnlineController::deletOnline(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                   std::string tokenKey) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:online:forceLogout", lang);
    onlineService.deletOnline(tokenKey);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[online.deletOnline] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
