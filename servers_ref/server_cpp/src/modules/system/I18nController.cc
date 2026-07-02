#include "modules/system/I18nController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"

using namespace drogon;

void I18nController::langs(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    Json::Value arr(Json::arrayValue);
    for (const auto& [lang, _] : I18n::catalogs()) arr.append(lang);
    callback(Common::ok(arr));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[i18n.langs] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void I18nController::translate(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    std::string lang = Common::reqLang(req);
    callback(Common::ok(I18n::t(req->getParameter("key"), lang)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[i18n.translate] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void I18nController::catalog(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                             std::string lang) {
  try {
    const auto& all = I18n::catalogs();
    auto it = all.find(lang);
    Json::Value obj(Json::objectValue);
    if (it != all.end())
      for (const auto& [key, value] : it->second) obj[key] = value;
    callback(Common::ok(obj));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[i18n.catalog] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
