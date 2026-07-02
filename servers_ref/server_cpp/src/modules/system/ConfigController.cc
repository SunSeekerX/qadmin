#include "modules/system/ConfigController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "modules/common/ExcelHttp.h"
#include "modules/system/ConfigService.h"
#include "common/DbUtil.h"

using namespace drogon;

namespace {
ConfigService configService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[config] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}
}  // namespace

void ConfigController::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:config:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(configService.list(req->getParameter("configName"), req->getParameter("configKey"),
                                            req->getParameter("configType"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[config.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 导出参数列表 Excel（对齐 NestJS @Post('export')，configType 字典 sys_yes_no）
void ConfigController::exportExcel(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:config:export", lang);
    Json::Value data = configService.list(req->getParameter("configName"), req->getParameter("configKey"),
                                           req->getParameter("configType"), 0, 0);
    std::vector<Excel::Column> cols = {
        {"configId", "参数主键", "", "", {}, "", "", false},
        {"configName", "参数名称", "", "", {}, "", "", false},
        {"configKey", "参数键名", "", "", {}, "", "", false},
        {"configValue", "参数键值", "", "", {}, "", "", false},
        {"configType", "系统内置", "sys_yes_no", "", {}, "", "", false},
    };
    callback(ExcelHttp::download(Excel::exportXlsx(cols, data["rows"], ExcelHttp::dictResolver()), "config.xlsx"));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[config.export] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ConfigController::refreshCache(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:config:remove", lang);
    configService.refreshCache();
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[config.refreshCache] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ConfigController::oneByConfigKey(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                      std::string configKey) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:config:query", lang);
    callback(Common::ok(configService.lazyFindByConfigKey(configKey)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[config.oneByConfigKey] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ConfigController::add(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:config:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "configName", lang);
    Validate::reqString(*body, "configKey", lang);
    Validate::reqString(*body, "configValue", lang);
    Validate::reqString(*body, "configType", lang);
    Validate::length(*body, "configKey", 0, 100, lang);   // @MaxLength(100)
    Validate::length(*body, "configValue", 0, 500, lang);  // @MaxLength(500)
    Validate::isIn(*body, "configType", {"Y", "N"}, lang);  // @IsIn(['Y','N'])
    configService.addOrUpdate(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[config.add] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ConfigController::update(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:config:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::length(*body, "configKey", 0, 100, lang);   // @MaxLength(100)
    Validate::length(*body, "configValue", 0, 500, lang);  // @MaxLength(500)
    Validate::isIn(*body, "configType", {"Y", "N"}, lang);  // @IsIn(['Y','N'])
    configService.addOrUpdate(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[config.update] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ConfigController::remove(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                              std::string configIds) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:config:remove", lang);
    configService.remove(DbUtil::parseIdList(configIds));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[config.remove] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ConfigController::one(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                           std::string configId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:config:query", lang);
    callback(Common::ok(configService.findById(pathId(configId, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[config.one] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
