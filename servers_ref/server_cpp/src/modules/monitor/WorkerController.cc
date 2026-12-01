#include "modules/monitor/WorkerController.h"
#include "modules/monitor/worker_stream.h"

#include <algorithm>

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "modules/monitor/TrendSamplerService.h"
#include "modules/monitor/WorkerQueryService.h"
#include "worker/WorkerRegistry.h"

using namespace drogon;

void WorkerController::stream(const HttpRequestPtr& request, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    Authz::checkPermission(request, "monitor:resource:list", Common::reqLang(request));
    auto response = HttpResponse::newAsyncStreamResponse([request](ResponseStreamPtr stream) { workerStreamFeed().add(request, std::move(stream)); }, true);
    response->setContentTypeString("text/event-stream");
    response->addHeader("Cache-Control", "no-cache, no-transform");
    response->addHeader("X-Accel-Buffering", "no");
    response->setCloseConnection(true);
    callback(response);
  } catch (const ApiException& error) {
    auto response = Common::fail(error);
    response->setStatusCode(error.code == 401 ? k401Unauthorized : k403Forbidden);
    callback(response);
  }
}

namespace {
WorkerQueryService workerQueryService;
}  // namespace

void WorkerController::getWorkerList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:resource:list", lang);
    callback(Common::ok(workerQueryService.getWorkerList()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[worker.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void WorkerController::getAllWorkerMetrics(const HttpRequestPtr& req,
                                           std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:resource:list", lang);
    callback(Common::ok(workerQueryService.getAllWorkerMetrics()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[worker.metrics] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 趋势：无 workerId→本端；'all'→在线他端快照 + 本端；指定→本端实时或他端快照（对齐 NestJS getTrends）
void WorkerController::getTrends(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "monitor:resource:list", lang);
    std::string workerId = req->getParameter("workerId");
    const std::string self = WorkerRegistry::instance().workerId();
    auto& sampler = TrendSamplerService::instance();

    if (workerId.empty() || workerId == self) {
      callback(Common::ok(sampler.getTrends()));
      return;
    }
    if (workerId == "all") {
      auto online = workerQueryService.getOnlineWorkerIds();
      std::vector<std::string> others;
      for (const auto& w : online)
        if (w != self) others.push_back(w);
      Json::Value out = sampler.getAllWorkerTrends(others);
      out[self] = sampler.getTrends();
      callback(Common::ok(out));
      return;
    }
    // 指定的他端：返回该 worker 的单个 trends 对象，无快照则 null（对齐 NestJS result[workerId] ?? null）
    Json::Value all = sampler.getAllWorkerTrends({workerId});
    callback(Common::ok(all.isMember(workerId) ? all[workerId] : Json::Value(Json::nullValue)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[worker.trends] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
