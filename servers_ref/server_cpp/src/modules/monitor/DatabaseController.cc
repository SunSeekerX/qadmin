#include "modules/monitor/DatabaseController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "modules/monitor/DatabaseService.h"
#include "common/DbUtil.h"

using namespace drogon;

void DatabaseController::getTables(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkRole(req, "admin", lang);
    callback(Common::ok(DatabaseService::listTables()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[database.getTables] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DatabaseController::getColumns(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                    std::string tableName) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkRole(req, "admin", lang);
    callback(Common::ok(DatabaseService::getColumns(tableName, lang)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[database.getColumns] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DatabaseController::getIndexes(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                    std::string tableName) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkRole(req, "admin", lang);
    callback(Common::ok(DatabaseService::getIndexes(tableName, lang)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[database.getIndexes] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DatabaseController::getData(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                 std::string tableName) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkRole(req, "admin", lang);
    auto page = DbUtil::page(req);
    long pageNum = page.take > 0 ? (page.skip / page.take + 1) : 1;
    callback(Common::ok(DatabaseService::getTableData(
        tableName, req->getParameter("filterColumn"), req->getParameter("filterValue"),
        req->getParameter("filterMode"), req->getParameter("orderByColumn"), req->getParameter("isAsc"), pageNum,
        page.take, lang)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[database.getData] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DatabaseController::getCreateSql(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                      std::string tableName) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkRole(req, "admin", lang);
    callback(Common::ok(DatabaseService::getCreateSql(tableName, lang)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[database.getCreateSql] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
