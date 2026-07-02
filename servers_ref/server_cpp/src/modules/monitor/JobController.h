// 任务管理控制器 — 路由对齐 NestJS @Controller('monitor') 下 job/* + jobLog/*，前缀 /api-cpp
// 固定路径(job/list, job/export, job/run, job/changeStatus, jobLog/*)在 job/{jobId} 通配之前声明

#pragma once

#include <drogon/HttpController.h>

class JobController : public drogon::HttpController<JobController> {
 public:
  METHOD_LIST_BEGIN
  ADD_METHOD_TO(JobController::addJob, "/api-cpp/monitor/job", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(JobController::updateJob, "/api-cpp/monitor/job", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(JobController::jobList, "/api-cpp/monitor/job/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(JobController::exportJob, "/api-cpp/monitor/job/export", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(JobController::run, "/api-cpp/monitor/job/run", drogon::Put, "JwtAuthFilter");
  ADD_METHOD_TO(JobController::changeStatus, "/api-cpp/monitor/job/changeStatus", drogon::Put, "JwtAuthFilter");
  // 调度日志（固定路径，须在 job/{jobIds} 之前）
  ADD_METHOD_TO(JobController::jobLogList, "/api-cpp/monitor/jobLog/list", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(JobController::exportJobLog, "/api-cpp/monitor/jobLog/export", drogon::Post, "JwtAuthFilter");
  ADD_METHOD_TO(JobController::cleanJobLog, "/api-cpp/monitor/jobLog/clean", drogon::Delete, "JwtAuthFilter");
  ADD_METHOD_TO(JobController::deleteJobLog, "/api-cpp/monitor/jobLog/{jobLogIds}", drogon::Delete, "JwtAuthFilter");
  // 任务通配（声明在固定路径之后）
  ADD_METHOD_TO(JobController::oneJob, "/api-cpp/monitor/job/{jobId}", drogon::Get, "JwtAuthFilter");
  ADD_METHOD_TO(JobController::deleteJob, "/api-cpp/monitor/job/{jobIds}", drogon::Delete, "JwtAuthFilter");
  METHOD_LIST_END

  void addJob(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void updateJob(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void jobList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void exportJob(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void oneJob(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
              std::string jobId);
  void run(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void deleteJob(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                 std::string jobIds);
  void changeStatus(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void jobLogList(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void exportJobLog(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void cleanJobLog(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);
  void deleteJobLog(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback,
                    std::string jobLogIds);
};
