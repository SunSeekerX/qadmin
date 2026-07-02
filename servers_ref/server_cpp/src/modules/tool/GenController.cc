#include "modules/tool/GenController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/DbUtil.h"
#include "modules/tool/GenService.h"

using namespace drogon;

namespace {
long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[gen] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}

// 逗号分隔字符串 → 非空段（用于 tables/tableIds 查询参数）
std::vector<std::string> splitCsv(const std::string& csv) {
  std::vector<std::string> out;
  size_t start = 0;
  while (start <= csv.size()) {
    size_t comma = csv.find(',', start);
    std::string seg = csv.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
    if (!seg.empty()) out.push_back(seg);
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  return out;
}
}  // namespace

void GenController::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "tool:gen:list", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(GenService::instance().list(req->getParameter("tableName"), req->getParameter("tableComment"),
                                                    page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[gen.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void GenController::dbList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "tool:gen:list", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(GenService::instance().listDbTables(req->getParameter("tableName"),
                                                            req->getParameter("tableComment"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[gen.dbList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void GenController::preview(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                            std::string tableId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "tool:gen:preview", lang);
    callback(Common::ok(GenService::instance().preview(pathId(tableId, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[gen.preview] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void GenController::genCode(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                            std::string tableName) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "tool:gen:code", lang);
    callback(Common::ok(GenService::instance().genCode(tableName)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[gen.genCode] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void GenController::synchDb(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                            std::string tableName) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "tool:gen:edit", lang);
    GenService::instance().synchDb(tableName);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[gen.synchDb] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 批量生成代码打包 zip 下载（tables=a,b 查询参数）。二进制响应，不走信封
void GenController::batchGenCode(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "tool:gen:code", lang);
    std::string zip = GenService::instance().batchGenCode(splitCsv(req->getParameter("tables")));
    auto resp = HttpResponse::newHttpResponse();
    resp->setStatusCode(k200OK);
    resp->setContentTypeString("application/zip");
    resp->addHeader("Content-Disposition", "attachment; filename=\"qadmin.zip\"");
    resp->setBody(std::move(zip));
    callback(resp);
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[gen.batchGenCode] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 导入表（tables=a,b 查询参数，非 body）
void GenController::importTable(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "tool:gen:import", lang);
    GenService::instance().importTables(splitCsv(req->getParameter("tables")));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[gen.importTable] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void GenController::update(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "tool:gen:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    GenService::instance().update(*body);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[gen.update] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void GenController::remove(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                           std::string tableIds) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "tool:gen:remove", lang);
    GenService::instance().remove(DbUtil::parseIdList(tableIds));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[gen.remove] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 表 + 字段详情（editTable 用：data = { info, rows, tables }）
void GenController::getInfo(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                           std::string tableId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "tool:gen:query", lang);
    Json::Value table = GenService::instance().getInfo(pathId(tableId, lang));
    Json::Value data(Json::objectValue);
    data["info"] = table;
    data["rows"] = table.isMember("columns") ? table["columns"] : Json::Value(Json::arrayValue);
    data["tables"] = Json::Value(Json::arrayValue);
    callback(Common::ok(data));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[gen.getInfo] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
