#include "modules/system/UiPrefController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Validate.h"
#include "modules/system/ConfigService.h"
#include "common/DbUtil.h"
#include "modules/system/UiPrefService.h"

using namespace drogon;

namespace {
UiPrefService uiPrefService;
ConfigService configService;
}  // namespace

void UiPrefController::getPagination(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    long userId = DbUtil::currentUserId(req);
    std::string configValue = configService.lazyFindByConfigKey("pagination_page_sizes_admin");
    Json::Value data(Json::objectValue);
    data["pageSizes"] = UiPrefService::parsePageSizes(configValue);
    data["pagination"] = uiPrefService.getPagination(userId);
    callback(Common::ok(data));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[uiPref.getPagination] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void UiPrefController::setPagination(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqNonEmptyString(*body, "key", lang);
    Validate::length(*body, "key", 0, 100, lang);
    Validate::reqIntRange(*body, "size", 1, 1000, lang);
    long userId = DbUtil::currentUserId(req);
    uiPrefService.setPagination(userId, (*body)["key"].asString(), (*body)["size"].asInt64());
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[uiPref.setPagination] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
