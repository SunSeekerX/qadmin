#include "modules/monitor/worker_stream.h"
#include "modules/monitor/WorkerQueryService.h"
#include "modules/login/JwtAuthFilter.h"
#include "common/Common.h"
#include <drogon/drogon.h>
#include <atomic>
#include <cstdlib>
#include <iostream>

static std::atomic<int> metricValue{101}, samples{0};
static std::atomic<bool> allowed{true}, tenantValid{true};
Json::Value WorkerQueryService::getAllWorkerMetrics() {
  samples++;
  Json::Value data(Json::objectValue), worker(Json::objectValue);
  worker["id"] = "go_fixture";
  data["workers"] = Json::Value(Json::arrayValue);
  data["workers"].append(worker);
  data["metrics"]["value"] = metricValue.load();
  data["slots"] = Json::Value(Json::objectValue);
  return data;
}
void JwtAuthFilter::doFilter(const drogon::HttpRequestPtr&, drogon::FilterCallback&&, drogon::FilterChainCallback&& next) { next(); }
static bool authorize(const drogon::HttpRequestPtr& request) { return allowed && tenantValid && request->getHeader("authorization") == "Bearer worker"; }

int main(int argc, char **argv) {
  (void)argc;
  WorkerStreamFeed feed([] { return WorkerQueryService().getAllWorkerMetrics(); }, authorize);
  auto& app = drogon::app();
  app.setThreadNum(2).setLogLevel(trantor::Logger::kError).addListener("127.0.0.1", (uint16_t)std::atoi(argv[1]));
  app.registerHandler("/api-cpp/monitor/dashboard/worker-stream", [&feed](const drogon::HttpRequestPtr& request, std::function<void(const drogon::HttpResponsePtr&)>&& callback) {
    if (!authorize(request)) { auto response = drogon::HttpResponse::newHttpResponse(); response->setStatusCode(drogon::k403Forbidden); callback(response); return; }
    auto response = drogon::HttpResponse::newAsyncStreamResponse([&feed, request](drogon::ResponseStreamPtr stream) { feed.add(request, std::move(stream)); }, true);
    response->setContentTypeString("text/event-stream");
    response->addHeader("Cache-Control", "no-cache, no-transform");
    response->addHeader("X-Accel-Buffering", "no");
    response->setCloseConnection(true);
    callback(response);
  }, {drogon::Get});
  app.registerHandler("/fixture/{action}", [&feed](const drogon::HttpRequestPtr& request, std::function<void(const drogon::HttpResponsePtr&)>&& callback, const std::string& action) {
    if (action == "value") metricValue = std::stoi(request->getParameter("value"));
    if (action == "revoke") allowed = false;
    if (action == "tenant-expire") tenantValid = false;
    if (action == "restore") { allowed = true; tenantValid = true; }
    Json::Value data(Json::objectValue); data["samples"] = samples.load();
    callback(drogon::HttpResponse::newHttpJsonResponse(data));
    if (action == "stop") { feed.stop(); drogon::app().getLoop()->runAfter(0.1, [] { drogon::app().quit(); }); }
  }, {drogon::Get});
  std::cout << "worker fixture ready" << std::endl;
  app.run();
  feed.stop();
}
