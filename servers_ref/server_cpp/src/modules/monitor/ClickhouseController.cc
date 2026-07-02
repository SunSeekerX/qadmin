#include "modules/monitor/ClickhouseController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "modules/monitor/ClickhouseService.h"
#include "common/DbUtil.h"

using namespace drogon;

void ClickhouseController::getTables(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:clickhouse:list", lang);
    callback(Common::ok(ClickhouseService::getTables()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[clickhouse.getTables] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ClickhouseController::getColumns(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                      std::string tableName) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:clickhouse:list", lang);
    callback(Common::ok(ClickhouseService::getColumns(tableName, lang)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[clickhouse.getColumns] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ClickhouseController::getTableData(const HttpRequestPtr& req,
                                        std::function<void(const HttpResponsePtr&)>&& callback, std::string tableName) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:clickhouse:list", lang);
    auto page = DbUtil::page(req);
    long pageNum = page.take > 0 ? (page.skip / page.take + 1) : 1;
    callback(Common::ok(ClickhouseService::getTableData(
        tableName, req->getParameter("filterColumn"), req->getParameter("filterValue"),
        req->getParameter("filterMode"), req->getParameter("orderByColumn"), req->getParameter("isAsc"), pageNum,
        page.take, lang)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[clickhouse.getTableData] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ClickhouseController::getCreateSql(const HttpRequestPtr& req,
                                        std::function<void(const HttpResponsePtr&)>&& callback, std::string tableName) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:clickhouse:list", lang);
    callback(Common::ok(ClickhouseService::getCreateSql(tableName, lang)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[clickhouse.getCreateSql] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ClickhouseController::getDdlContent(const HttpRequestPtr& req,
                                         std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:clickhouse:list", lang);
    callback(Common::ok(ClickhouseService::getDdlContent(lang)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[clickhouse.getDdlContent] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ClickhouseController::getSchemaSnapshot(const HttpRequestPtr& req,
                                             std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:clickhouse:list", lang);
    callback(Common::ok(ClickhouseService::getSchemaSnapshot()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[clickhouse.getSchemaSnapshot] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ClickhouseController::getSchemaDiff(const HttpRequestPtr& req,
                                         std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:clickhouse:list", lang);
    callback(Common::ok(ClickhouseService::getSchemaDiff(lang)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[clickhouse.getSchemaDiff] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ClickhouseController::executeDdl(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:clickhouse:ddl", lang);
    callback(Common::ok(ClickhouseService::executeDdl(lang)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[clickhouse.executeDdl] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
