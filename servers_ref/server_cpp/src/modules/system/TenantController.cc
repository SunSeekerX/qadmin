#include "modules/system/TenantController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/RedisKeys.h"
#include "common/RedisUtil.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "modules/system/ConfigService.h"
#include "common/DbUtil.h"
#include "modules/system/TenantService.h"

using namespace drogon;

namespace {
TenantService tenantService;
ConfigService configService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[tenant] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}

// 平台超管校验：仅系统租户(tenantId=0)可操作平台级资源（对齐 NestJS PlatformAdminGuard）
void assertPlatformAdmin(const HttpRequestPtr& req, const std::string& lang) {
  if (DbUtil::currentTenantId(req) != TenantService::kSystemTenantId)
    throw ApiException(I18n::t("common.forbidden", lang), 403);  // 仅平台超级管理员可操作
}
}  // namespace

void TenantController::simpleList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    callback(Common::ok(tenantService.getSimpleList()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant.simpleList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void TenantController::getIdByWebsite(const HttpRequestPtr& req,
                                      std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    long id = tenantService.getTenantIdByWebsite(req->getParameter("website"));
    callback(Common::ok(id ? Json::Value(static_cast<Json::Int64>(id)) : Json::Value(Json::nullValue)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant.getIdByWebsite] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void TenantController::getIdByName(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    long id = tenantService.getTenantIdByName(req->getParameter("name"));
    callback(Common::ok(id ? Json::Value(static_cast<Json::Int64>(id)) : Json::Value(Json::nullValue)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant.getIdByName] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void TenantController::registerTenant(const HttpRequestPtr& req,
                                      std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    // 限流（对齐 NestJS @Throttle(5/60s)）：按 IP INCR 计数，首次置 60s TTL，超 5 次拒绝
    std::string throttleKey = RedisKeys::tenantRegisterThrottle(Common::reqIp(req));
    long hits = RedisUtil::incr(throttleKey);
    if (hits == 1) RedisUtil::expire(throttleKey, 60);
    if (hits > 5) throw I18n::bizError("TOO_MANY_REQUESTS", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    // DTO 必填校验（对齐 NestJS ReqRegisterSysTenantDto，须在验证码门控之前）
    Validate::reqString(*body, "uuid", lang);
    Validate::reqString(*body, "code", lang);
    Validate::reqString(*body, "name", lang);
    Validate::reqString(*body, "username", lang);
    Validate::reqString(*body, "password", lang);
    // 注册开关
    std::string enabled = configService.lazyFindByConfigKey("tenant_register_enabled");
    if (enabled != "true" && enabled != "1" && enabled != "Y") throw ApiException(I18n::t("common.fail", lang), 500);
    // 图形验证码门控（uuid+code，对齐 NestJS checkImgCaptcha）
    std::string uuid = (*body)["uuid"].asString();
    std::string code = (*body)["code"].asString();
    auto stored = RedisUtil::get(RedisKeys::captcha(uuid));
    if (!stored || *stored != code) throw I18n::bizError("CAPTCHA_ERROR", lang);
    RedisUtil::del(RedisKeys::captcha(uuid));
    // 默认套餐
    std::string packageIdStr = configService.lazyFindByConfigKey("tenant_register_package_id");
    long packageId = 0;
    try {
      packageId = std::stol(packageIdStr);
    } catch (...) {
    }
    if (packageId <= 0) throw ApiException(I18n::t("common.fail", lang), 500);  // 注册套餐未配置

    Json::Value addBody(Json::objectValue);
    addBody["name"] = (*body)["name"];
    addBody["contactName"] = body->get("contactName", "");
    addBody["contactMobile"] = body->get("contactMobile", "");
    addBody["status"] = "0";
    addBody["packageId"] = static_cast<Json::Int64>(packageId);
    addBody["accountCount"] = 0;
    addBody["username"] = (*body)["username"];
    addBody["password"] = (*body)["password"];
    tenantService.createTenant(addBody, "register");
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant.register] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void TenantController::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    assertPlatformAdmin(req, lang);
    Authz::checkPermission(req, "system:tenant:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(
        tenantService.list(req->getParameter("name"), req->getParameter("status"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void TenantController::add(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    assertPlatformAdmin(req, lang);
    Authz::checkPermission(req, "system:tenant:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    tenantService.createTenant(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant.add] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void TenantController::update(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    assertPlatformAdmin(req, lang);
    Authz::checkPermission(req, "system:tenant:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    tenantService.updateTenant(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant.update] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void TenantController::remove(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                              std::string ids) {
  std::string lang = Common::reqLang(req);
  try {
    assertPlatformAdmin(req, lang);
    Authz::checkPermission(req, "system:tenant:remove", lang);
    tenantService.deleteTenant(DbUtil::parseIdList(ids), DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant.remove] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void TenantController::one(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                           std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    assertPlatformAdmin(req, lang);
    Authz::checkPermission(req, "system:tenant:query", lang);
    callback(Common::ok(tenantService.findById(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[tenant.one] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
