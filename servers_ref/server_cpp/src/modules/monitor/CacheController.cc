#include "modules/monitor/CacheController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "modules/monitor/CacheService.h"

using namespace drogon;

void CacheController::getRedisInfo(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:cache:list", lang);
    callback(Common::ok(CacheService::getRedisInfo()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[cache.getRedisInfo] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void CacheController::getNames(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:cache:list", lang);
    callback(Common::ok(CacheService::getNames()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[cache.getNames] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void CacheController::getKeys(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                              std::string cacheName) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:cache:list", lang);
    callback(Common::ok(CacheService::getKeys(cacheName, lang)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[cache.getKeys] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void CacheController::getValue(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                               std::string cacheName, std::string cacheKey) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:cache:list", lang);
    callback(Common::ok(CacheService::getValue(cacheName, cacheKey, lang)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[cache.getValue] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void CacheController::clearCacheAll(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:cache:remove", lang);
    CacheService::clearCacheAll();
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[cache.clearCacheAll] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void CacheController::clearCacheName(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                     std::string cacheName) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:cache:remove", lang);
    CacheService::clearCacheName(cacheName, lang);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[cache.clearCacheName] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void CacheController::clearCacheKey(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                    std::string cacheKey) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:cache:remove", lang);
    CacheService::clearCacheKey(cacheKey, lang);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[cache.clearCacheKey] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
