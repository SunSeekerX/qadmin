#include "modules/system/DictController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules/common/ExcelHttp.h"
#include "modules/system/DictService.h"

using namespace drogon;

namespace {
DictService dictService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[dict] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}
}  // namespace

void DictController::typeList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dict:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(dictService.typeList(req->getParameter("dictName"), req->getParameter("dictType"),
                                              req->getParameter("status"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.typeList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DictController::refreshCache(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dict:remove", lang);
    dictService.refreshCache();
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.refreshCache] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 导出字典类型 Excel（对齐 NestJS @Post('dict/type/export')，status 字典 sys_normal_disable）
void DictController::exportType(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dict:export", lang);
    Json::Value data = dictService.typeList(req->getParameter("dictName"), req->getParameter("dictType"),
                                            req->getParameter("status"), 0, 0);
    std::vector<Excel::Column> cols = {
        {"dictId", "字典编码", "", "", {}, "", "", false},
        {"dictName", "字典名称", "", "", {}, "", "", false},
        {"dictType", "字典类型", "", "", {}, "", "", false},
        {"status", "状态", "sys_normal_disable", "", {}, "", "", false},
    };
    callback(ExcelHttp::download(Excel::exportXlsx(cols, data["rows"], ExcelHttp::dictResolver()), "dictType.xlsx"));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.exportType] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DictController::optionselect(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dict:query", lang);
    callback(Common::ok(dictService.typeAll()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.optionselect] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DictController::addType(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dict:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "dictName", lang);
    Validate::reqString(*body, "dictType", lang);
    Validate::reqString(*body, "status", lang);
    Validate::length(*body, "dictType", 0, 100, lang);  // @MaxLength(100)
    dictService.addOrUpdateType(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.addType] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DictController::updateType(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dict:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::length(*body, "dictType", 0, 100, lang);  // @MaxLength(100)
    dictService.addOrUpdateType(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.updateType] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DictController::removeType(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                std::string typeIds) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dict:remove", lang);
    dictService.deleteTypes(DbUtil::parseIdList(typeIds));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.removeType] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DictController::oneType(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                             std::string typeId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dict:query", lang);
    callback(Common::ok(dictService.findTypeById(pathId(typeId, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.oneType] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DictController::dataByType(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                std::string dictType) {
  // 前端 useDict 全站通用，仅登录可访问，不挂细粒度权限（对齐 NestJS）
  std::string lang = Common::reqLang(req);
  try {
    callback(Common::ok(dictService.getDictDataByDictType(dictType)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.dataByType] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DictController::dataList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dict:query", lang);
    // dictType 为必填查询参数（对齐 NestJS @IsNotEmpty），缺失校验失败
    if (req->getParameter("dictType").empty()) throw I18n::bizError("VALIDATION_FAILED", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(dictService.dataList(req->getParameter("dictType"), req->getParameter("dictLabel"),
                                             req->getParameter("status"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.dataList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 导出字典数据 Excel（对齐 NestJS @Post('dict/data/export')，status 字典 sys_normal_disable）
void DictController::exportData(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dict:export", lang);
    Json::Value data = dictService.dataList(req->getParameter("dictType"), req->getParameter("dictLabel"),
                                            req->getParameter("status"), 0, 0);
    std::vector<Excel::Column> cols = {
        {"dictCode", "字典编码", "", "", {}, "", "", false},
        {"dictSort", "字典排序", "", "", {}, "", "", false},
        {"dictLabel", "字典标签", "", "", {}, "", "", false},
        {"dictValue", "字典键值", "", "", {}, "", "", false},
        {"status", "状态", "sys_normal_disable", "", {}, "", "", false},
    };
    callback(ExcelHttp::download(Excel::exportXlsx(cols, data["rows"], ExcelHttp::dictResolver()), "dictData.xlsx"));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.exportData] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DictController::addData(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dict:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqNumber(*body, "dictSort", lang);
    Validate::reqString(*body, "dictLabel", lang);
    Validate::reqString(*body, "dictValue", lang);
    Validate::reqString(*body, "status", lang);
    Validate::reqString(*body, "dictType", lang);
    dictService.addOrUpdateData(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.addData] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DictController::updateData(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dict:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    dictService.addOrUpdateData(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.updateData] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DictController::removeData(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                std::string dictCodes) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dict:remove", lang);
    dictService.deleteData(DbUtil::parseIdList(dictCodes));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.removeData] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DictController::oneData(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                             std::string dictCode) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dict:query", lang);
    callback(Common::ok(dictService.findDataById(pathId(dictCode, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dict.oneData] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
