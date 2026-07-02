#include "modules/monitor/JobController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/DbUtil.h"
#include "modules/common/ExcelHttp.h"
#include "modules/monitor/JobService.h"

using namespace drogon;

namespace {
long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[job] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}
}  // namespace

void JobController::addJob(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:job:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    JobService::instance().addJob(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[job.addJob] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void JobController::updateJob(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:job:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    JobService::instance().updateJob(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[job.updateJob] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void JobController::jobList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:job:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(JobService::instance().jobList(req->getParameter("jobName"), req->getParameter("jobGroup"),
                                                       req->getParameter("status"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[job.jobList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void JobController::oneJob(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                           std::string jobId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:job:query", lang);
    callback(Common::ok(JobService::instance().oneJob(pathId(jobId, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[job.oneJob] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 导出任务列表 Excel（对齐 NestJS @Post('job/export')）
void JobController::exportJob(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:job:export", lang);
    Json::Value data = JobService::instance().jobList(req->getParameter("jobName"), req->getParameter("jobGroup"),
                                                      req->getParameter("status"), 0, 0);
    std::vector<Excel::Column> cols = {
        {"jobName", "任务名称", "", "", {}, "", "", false},
        {"jobGroup", "任务组名", "sys_job_group", "", {}, "", "", false},
        {"invokeTarget", "调用目标字符串", "", "", {}, "", "", false},
        {"cronExpression", "cron执行表达式", "", "", {}, "", "", false},
        {"misfirePolicy", "计划执行错误策略", "", "", {{"1", "立即执行"}, {"2", "执行一次"}, {"3", "放弃执行"}}, "", "", false},
        {"status", "状态", "sys_job_status", "", {}, "", "", false},
    };
    callback(ExcelHttp::download(Excel::exportXlsx(cols, data["rows"], ExcelHttp::dictResolver()), "job.xlsx"));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[job.export] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void JobController::run(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:job:edit", lang);
    auto body = req->getJsonObject();
    if (!body || !body->isMember("jobId")) throw I18n::bizError("VALIDATION_FAILED", lang);
    long jobId = (*body)["jobId"].isString() ? std::stol((*body)["jobId"].asString()) : (*body)["jobId"].asInt64();
    JobService::instance().once(jobId, lang);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[job.run] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void JobController::deleteJob(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                              std::string jobIds) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:job:remove", lang);
    JobService::instance().deleteJob(DbUtil::parseIdList(jobIds));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[job.deleteJob] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void JobController::changeStatus(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:job:changeStatus", lang);
    auto body = req->getJsonObject();
    if (!body || !body->isMember("jobId")) throw I18n::bizError("VALIDATION_FAILED", lang);
    long jobId = (*body)["jobId"].isString() ? std::stol((*body)["jobId"].asString()) : (*body)["jobId"].asInt64();
    std::string status = (*body)["status"].asString();
    JobService::instance().changeStatus(jobId, status, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[job.changeStatus] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void JobController::jobLogList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:job:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(JobService::instance().jobLogList(
        req->getParameter("jobName"), req->getParameter("jobGroup"), req->getParameter("status"),
        req->getParameter("params[beginTime]"), req->getParameter("params[endTime]"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[job.jobLogList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 导出调度日志 Excel（对齐 NestJS @Post('jobLog/export')）
void JobController::exportJobLog(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:job:export", lang);
    Json::Value data = JobService::instance().jobLogList(
        req->getParameter("jobName"), req->getParameter("jobGroup"), req->getParameter("status"),
        req->getParameter("params[beginTime]"), req->getParameter("params[endTime]"), 0, 0);
    std::vector<Excel::Column> cols = {
        {"jobName", "任务名称", "", "", {}, "", "", false},
        {"jobGroup", "任务组名", "sys_job_group", "", {}, "", "", false},
        {"invokeTarget", "调用目标字符串", "", "", {}, "", "", false},
        {"jobMessage", "日志信息", "", "", {}, "", "", false},
        {"status", "执行状态", "sys_common_status", "", {}, "", "", false},
        {"exceptionInfo", "异常信息", "", "", {}, "", "", false},
        {"createTime", "创建时间", "", "yyyy-MM-dd HH:mm:ss", {}, "", "", false},
    };
    callback(ExcelHttp::download(Excel::exportXlsx(cols, data["rows"], ExcelHttp::dictResolver()), "jobLog.xlsx"));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[job.exportJobLog] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void JobController::cleanJobLog(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:job:remove", lang);
    JobService::instance().cleanJobLog();
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[job.cleanJobLog] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void JobController::deleteJobLog(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                 std::string jobLogIds) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:job:remove", lang);
    JobService::instance().deleteJobLog(DbUtil::parseIdList(jobLogIds));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[job.deleteJobLog] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
