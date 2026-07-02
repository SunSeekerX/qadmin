#include "modules/system/TenantPackageController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules/system/TenantPackageService.h"
#include "modules/system/TenantService.h"

using namespace drogon;

namespace {
TenantPackageService packageService;
TenantService tenantService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[tenant-package] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}

void assertPlatformAdmin(const HttpRequestPtr& req, const std::string& lang) {
  if (DbUtil::currentTenantId(req) != TenantService::kSystemTenantId)
    throw ApiException(I18n::t("common.forbidden", lang), 403);  // 仅平台超级管理员可操作
}
}  // namespace

void TenantPackageController::enabledList(const HttpRequestPtr& req,
                                          std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    assertPlatformAdmin(req, lang);
    callback(Common::ok(packageService.listEnabled()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant-package.enabledList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void TenantPackageController::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    assertPlatformAdmin(req, lang);
    Authz::checkPermission(req, "system:tenant:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(
        packageService.list(req->getParameter("name"), req->getParameter("status"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant-package.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void TenantPackageController::add(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    assertPlatformAdmin(req, lang);
    Authz::checkPermission(req, "system:tenant:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "name", lang);
    Validate::reqArray(*body, "menuIds", lang);
    packageService.addPackage(*body);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant-package.add] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void TenantPackageController::update(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    assertPlatformAdmin(req, lang);
    Authz::checkPermission(req, "system:tenant:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    packageService.updatePackage(*body, [](long packageId, const std::vector<long>& menuIds) {
      tenantService.onPackageMenuChange(packageId, menuIds);
    });
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant-package.update] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void TenantPackageController::remove(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                     std::string ids) {
  std::string lang = Common::reqLang(req);
  try {
    assertPlatformAdmin(req, lang);
    Authz::checkPermission(req, "system:tenant:remove", lang);
    packageService.remove(DbUtil::parseIdList(ids), DbUtil::currentUserName(req),
                          [](long packageId) { return tenantService.countByPackageId(packageId); });
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant-package.remove] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void TenantPackageController::one(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                  std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    assertPlatformAdmin(req, lang);
    Authz::checkPermission(req, "system:tenant:query", lang);
    callback(Common::ok(packageService.findById(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant-package.one] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
