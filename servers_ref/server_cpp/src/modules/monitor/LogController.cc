#include "modules/monitor/LogController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/DbUtil.h"
#include "modules/common/ExcelHttp.h"
#include "modules/monitor/LogService.h"

using namespace drogon;

namespace {
LogService logService;
}  // namespace

void LogController::operLogList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:operlog:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(logService.operLogList(
        req->getParameter("title"), req->getParameter("operName"), req->getParameter("businessType"),
        req->getParameter("status"), req->getParameter("params[beginTime]"), req->getParameter("params[endTime]"),
        req->getParameter("orderByColumn"), req->getParameter("isAsc"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[log.operLogList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 导出操作日志 Excel（对齐 NestJS @Post('operlog/export')）
void LogController::exportOperLog(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:operlog:export", lang);
    Json::Value data = logService.operLogList(
        req->getParameter("title"), req->getParameter("operName"), req->getParameter("businessType"),
        req->getParameter("status"), req->getParameter("params[beginTime]"), req->getParameter("params[endTime]"),
        req->getParameter("orderByColumn"), req->getParameter("isAsc"), 0, 0);
    std::vector<Excel::Column> cols = {
        {"title", "模块标题", "", "", {}, "", "", false},
        {"businessType", "业务类型", "sys_oper_type", "", {}, "", "", false},
        {"method", "方法名称", "", "", {}, "", "", false},
        {"requestMethod", "请求方式", "", "", {}, "", "", false},
        {"operName", "操作人员", "", "", {}, "", "", false},
        {"operUrl", "请求URL", "", "", {}, "", "", false},
        {"operIp", "主机地址", "", "", {}, "", "", false},
        {"operLocation", "操作地点", "", "", {}, "", "", false},
        {"status", "操作状态", "sys_common_status", "", {}, "", "", false},
        {"operTime", "操作时间", "", "yyyy-MM-dd HH:mm:ss", {}, "", "", false},
    };
    callback(ExcelHttp::download(Excel::exportXlsx(cols, data["rows"], ExcelHttp::dictResolver()), "operlog.xlsx"));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[log.exportOperLog] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void LogController::cleanOperLog(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:operlog:remove", lang);
    logService.cleanOperLog();
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[log.cleanOperLog] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void LogController::deleteOperLog(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                  std::string operLogIds) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:operlog:remove", lang);
    logService.deleteOperLog(DbUtil::parseIdList(operLogIds));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[log.deleteOperLog] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void LogController::logininforList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:logininfor:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(logService.logininforList(
        req->getParameter("ipaddr"), req->getParameter("userName"), req->getParameter("status"),
        req->getParameter("params[beginTime]"), req->getParameter("params[endTime]"),
        req->getParameter("orderByColumn"), req->getParameter("isAsc"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[log.logininforList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 导出登录日志 Excel（对齐 NestJS @Post('logininfor/export')）
void LogController::exportLogininfor(const HttpRequestPtr& req,
                                     std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:logininfor:export", lang);
    Json::Value data = logService.logininforList(
        req->getParameter("ipaddr"), req->getParameter("userName"), req->getParameter("status"),
        req->getParameter("params[beginTime]"), req->getParameter("params[endTime]"),
        req->getParameter("orderByColumn"), req->getParameter("isAsc"), 0, 0);
    std::vector<Excel::Column> cols = {
        {"userName", "用户账号", "", "", {}, "", "", false},
        {"ipaddr", "登录IP地址", "", "", {}, "", "", false},
        {"loginLocation", "登录地点", "", "", {}, "", "", false},
        {"browser", "浏览器类型", "", "", {}, "", "", false},
        {"os", "浏览器操作系统类型", "", "", {}, "", "", false},
        {"status", "登录状态", "sys_common_status", "", {}, "", "", false},
        {"msg", "提示消息", "", "", {}, "", "", false},
        {"loginTime", "操作时间", "", "yyyy-MM-dd HH:mm:ss", {}, "", "", false},
    };
    callback(ExcelHttp::download(Excel::exportXlsx(cols, data["rows"], ExcelHttp::dictResolver()), "logininfor.xlsx"));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[log.exportLogininfor] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void LogController::cleanLogininfor(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:logininfor:remove", lang);
    logService.cleanLogininfor();
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[log.cleanLogininfor] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void LogController::deleteLogininfor(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                     std::string logininforIds) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:logininfor:remove", lang);
    logService.deleteLogininfor(DbUtil::parseIdList(logininforIds));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[log.deleteLogininfor] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
