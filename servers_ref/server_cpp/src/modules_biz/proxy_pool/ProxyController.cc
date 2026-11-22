#include "modules_biz/proxy_pool/ProxyController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules_biz/proxy_pool/ProxyHealthService.h"
#include "modules_biz/proxy_pool/ProxyPoolService.h"
#include "modules_biz/proxy_pool/ProxyStatsChService.h"
#include "modules_biz/proxy_pool/ProxyStressService.h"
#include "worker/WorkerRegistry.h"
#include "modules_biz/proxy_pool/TlsFingerprintService.h"

using namespace drogon;

namespace {
ProxyPoolService proxyService;
ProxyTenant requestTenant(const HttpRequestPtr& req) {
  return ProxyTenant(DbUtil::currentTenantId(req), Common::reqLang(req));
}
ProxyPoolService poolFor(const HttpRequestPtr& req) { return ProxyPoolService(requestTenant(req)); }
ProxyHealthService healthFor(const HttpRequestPtr& req) { return ProxyHealthService(&proxyService, requestTenant(req)); }

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[proxy] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}

// query 整数参数（缺失 has=false）
long qInt(const HttpRequestPtr& req, const char* k, bool& has) {
  std::string v = req->getParameter(k);
  has = !v.empty();
  if (!has) return 0;
  try {
    return std::stol(v);
  } catch (...) {
    has = false;
    return 0;
  }
}

// body 转 long 数组（{groupIds:[...]} / {proxyIds:[...]}）
std::vector<long> jsonLongArray(const Json::Value& arr) {
  std::vector<long> out;
  if (arr.isArray())
    for (const auto& v : arr)
      if (v.isIntegral()) out.push_back(v.asInt64());
  return out;
}
}  // namespace

// ========== 初始化 / 列表 ==========

void ProxyController::init(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    proxyService.seedRedisIfAbsent();  // 首次访问 seed-if-absent
    callback(Common::ok(poolFor(req).getInitData()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.init] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    bool hasStatus, hasHealthy, hasGroup, hasPageNum, hasPageSize;
    long status = qInt(req, "status", hasStatus);
    long isHealthy = qInt(req, "isHealthy", hasHealthy);
    long groupId = qInt(req, "groupId", hasGroup);
    long pageNum = qInt(req, "pageNum", hasPageNum);
    long pageSize = qInt(req, "pageSize", hasPageSize);
    callback(Common::ok(poolFor(req).list(req->getParameter("name"), static_cast<int>(status), hasStatus,
                                          static_cast<int>(isHealthy), hasHealthy, static_cast<int>(groupId), hasGroup,
                                          pageNum, pageSize)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::routeStats(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    callback(Common::ok(poolFor(req).getRouteStats()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.routeStats] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::getById(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                              std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    callback(Common::ok(poolFor(req).findById(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.getById] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== CRUD ==========

void ProxyController::create(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "name", lang);
    Validate::reqString(*body, "url", lang);
    callback(Common::ok(poolFor(req).create(*body, DbUtil::currentUserName(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.create] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::batchCreate(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:add", lang);
    auto body = req->getJsonObject();
    if (!body || !body->isMember("items")) throw I18n::bizError("VALIDATION_FAILED", lang);
    callback(Common::ok(poolFor(req).createMany((*body)["items"], DbUtil::currentUserName(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.batchCreate] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::update(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                             std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    poolFor(req).update(pathId(id, lang), *body, DbUtil::currentUserName(req));
    Json::Value out(Json::objectValue);
    out["message"] = "更新成功";
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.update] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::deleteOne(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:remove", lang);
    poolFor(req).deleteOne(pathId(id, lang));
    Json::Value out(Json::objectValue);
    out["message"] = "删除成功";
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.delete] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::batchDelete(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                  std::string ids) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:remove", lang);
    auto idList = DbUtil::parseIdList(ids);
    poolFor(req).deleteMany(idList);
    Json::Value out(Json::objectValue);
    out["message"] = "已删除 " + std::to_string(idList.size()) + " 个代理";
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.batchDelete] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== 健康检查 ==========

void ProxyController::checkProxy(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                 std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:edit", lang);
    callback(Common::ok(healthFor(req).checkProxyById(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.checkProxy] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 质量检测：诚实降级（cpp 的 Drogon HttpClient 不支持上游代理隧道，无法经隧道发 HTTP，不伪造分数；
// 对齐 server_c 形态：5 个已知 target 全 fail + grade F，说明写 message，前端可正常渲染，见 ProxyHealthService::checkProxyQuality）
void ProxyController::qualityCheck(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                   std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:edit", lang);
    callback(Common::ok(healthFor(req).checkProxyQuality(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.qualityCheck] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::healthCheckAll(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:edit", lang);
    bool started = healthFor(req).tryManualCheckAll();
    Json::Value out(Json::objectValue);
    out["started"] = started;
    out["message"] = started ? "健康检查完成" : "已有健康检查在进行中，请稍后重试";
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.healthCheckAll] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::batchCheckUrls(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:edit", lang);
    auto body = req->getJsonObject();
    std::vector<std::string> urls;
    if (body && body->isMember("urls") && (*body)["urls"].isArray())
      for (const auto& v : (*body)["urls"])
        if (v.isString()) urls.push_back(v.asString());
    if (urls.empty()) {
      Json::Value out(Json::objectValue);
      out["results"] = Json::Value(Json::arrayValue);
      out["truncated"] = false;
      out["total"] = 0;
      out["checked"] = 0;
      callback(Common::ok(out));
      return;
    }
    bool truncated = urls.size() > 100;
    size_t total = urls.size();
    if (truncated) urls.resize(100);
    Json::Value out(Json::objectValue);
    out["results"] = healthFor(req).checkProxyUrls(urls);
    out["truncated"] = truncated;
    out["total"] = static_cast<Json::Int64>(total);
    out["checked"] = static_cast<Json::Int64>(urls.size());
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.batchCheckUrls] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::getHealthHistory(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                       std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    callback(Common::ok(healthFor(req).getHealthHistory(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.getHealthHistory] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::clearHealthHistory(const HttpRequestPtr& req,
                                         std::function<void(const HttpResponsePtr&)>&& callback, std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:remove", lang);
    healthFor(req).clearHealthHistory(pathId(id, lang));
    Json::Value out(Json::objectValue);
    out["message"] = "已清除";
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.clearHealthHistory] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== 分组 ==========

void ProxyController::listGroups(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    callback(Common::ok(poolFor(req).listGroups()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.listGroups] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::createGroup(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "name", lang);
    callback(Common::ok(poolFor(req).createGroup(*body, DbUtil::currentUserName(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.createGroup] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::updateGroup(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                  std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    poolFor(req).updateGroup(pathId(id, lang), *body, DbUtil::currentUserName(req));
    Json::Value out(Json::objectValue);
    out["message"] = "更新成功";
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.updateGroup] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::deleteGroup(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                  std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:remove", lang);
    poolFor(req).deleteGroup(pathId(id, lang));
    Json::Value out(Json::objectValue);
    out["message"] = "删除成功";
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.deleteGroup] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::getProxyGroups(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                     std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    auto ids = poolFor(req).getProxyGroupIds(pathId(id, lang));
    Json::Value out(Json::objectValue);
    Json::Value arr(Json::arrayValue);
    for (long gid : ids) arr.append(gid);
    out["groupIds"] = arr;
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.getProxyGroups] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::setProxyGroups(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                     std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:edit", lang);
    auto body = req->getJsonObject();
    if (!body || !body->isMember("groupIds")) throw I18n::bizError("VALIDATION_FAILED", lang);
    poolFor(req).setProxyGroups(pathId(id, lang), jsonLongArray((*body)["groupIds"]));
    Json::Value out(Json::objectValue);
    out["message"] = "设置成功";
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.setProxyGroups] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::batchGetProxyGroups(const HttpRequestPtr& req,
                                          std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    auto body = req->getJsonObject();
    std::vector<long> proxyIds;
    if (body && body->isMember("proxyIds")) proxyIds = jsonLongArray((*body)["proxyIds"]);
    callback(Common::ok(poolFor(req).batchGetProxyGroups(proxyIds)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.batchGetProxyGroups] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== 配置 ==========

void ProxyController::getHealthCheckConfig(const HttpRequestPtr& req,
                                           std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    callback(Common::ok(poolFor(req).getHealthCheckConfig()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.getHealthCheckConfig] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::updateHealthCheckConfig(const HttpRequestPtr& req,
                                              std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    callback(Common::ok(poolFor(req).updateHealthCheckConfig(*body)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.updateHealthCheckConfig] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::getTransportConfig(const HttpRequestPtr& req,
                                         std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    callback(Common::ok(poolFor(req).getTransportConfig()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.getTransportConfig] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::updateTransportConfig(const HttpRequestPtr& req,
                                            std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    callback(Common::ok(poolFor(req).updateTransportConfig(*body)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.updateTransportConfig] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== 压测 ==========

void ProxyController::stressTestStart(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:edit", lang);
    auto body = req->getJsonObject();
    if (!body || !body->isMember("proxyId") || (*body)["proxyId"].asInt64() <= 0)
      throw ApiException("proxyId 必填", 400);
    callback(Common::ok(ProxyStressService::instance().startTask(*body, lang, requestTenant(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.stressTestStart] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// SSE：公开 + ticket 鉴权，直接返回 async stream 响应（不走 Common::ok 信封）
void ProxyController::stressTestStream(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                       std::string taskId) {
  try {
    std::string ticket = req->getParameter("ticket");
    callback(ProxyStressService::instance().buildSseResponse(taskId, ticket));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.stressTestStream] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::stressTestStop(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                     std::string taskId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:edit", lang);
    ProxyStressService::instance().stopTask(taskId, requestTenant(req));
    Json::Value out(Json::objectValue);
    out["message"] = "已停止";
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.stressTestStop] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::stressTestTasks(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    callback(Common::ok(ProxyStressService::instance().listTasks(requestTenant(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.stressTestTasks] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::stressTestTargets(const HttpRequestPtr& req,
                                        std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    callback(Common::ok(ProxyStressService::instance().getPresetTargets()));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.stressTestTargets] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== ClickHouse 统计（弱依赖：CH 不可用时 service 抛 503，透传降级）==========

void ProxyController::statsDashboard(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    std::string timeRange = req->getParameter("timeRange");
    callback(Common::ok(ProxyStatsChService::queryDashboard(timeRange.empty() ? "1h" : timeRange, requestTenant(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.statsDashboard] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::statsSwitchLogs(const HttpRequestPtr& req,
                                      std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    bool hasProxyId;
    long proxyId = qInt(req, "proxyId", hasProxyId);
    bool hasPageNum, hasPageSize;
    long pageNum = qInt(req, "pageNum", hasPageNum);
    long pageSize = qInt(req, "pageSize", hasPageSize);
    if (!hasPageSize || pageSize <= 0) pageSize = 50;
    if (!hasPageNum || pageNum <= 0) pageNum = 1;
    long offset = (pageNum - 1) * pageSize;
    callback(Common::ok(ProxyStatsChService::querySwitchLogs(proxyId, hasProxyId, req->getParameter("switchSource"),
                                                             req->getParameter("contextKey"), pageSize, offset, requestTenant(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.statsSwitchLogs] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::latencyTrend(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                   std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    std::string timeRange = req->getParameter("timeRange");
    callback(Common::ok(ProxyStatsChService::queryLatencyTrend(pathId(id, lang), timeRange.empty() ? "1h" : timeRange,
                                                              req->getParameter("contextKey"), requestTenant(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.latencyTrend] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::contextHistory(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                     std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    std::string timeRange = req->getParameter("timeRange");
    callback(Common::ok(
        ProxyStatsChService::queryContextHistory(pathId(id, lang), timeRange.empty() ? "1h" : timeRange, requestTenant(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.contextHistory] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// per-context 统计（对齐 NestJS getProxyContextStats 的响应 shape {workerId, stats:[]}）。
// cpp 为参考后端不承载转发流量、无进程内 proxyStates 运行态引擎（见 ProxyStressService.h knownGap），
// 故 stats 恒空——与 NestJS 在无转发流量的测试环境下返回空 stats 的行为一致，保持契约 shape 对齐。
void ProxyController::contextStats(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                   std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    poolFor(req).findById(pathId(id, lang));
    Json::Value out(Json::objectValue);
    out["workerId"] = WorkerRegistry::instance().workerId();
    out["stats"] = Json::Value(Json::arrayValue);
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.contextStats] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== TLS 指纹配置 ==========

void ProxyController::listTlsProfiles(const HttpRequestPtr& req,
                                      std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    callback(Common::ok(TlsFingerprintService::findAll(requestTenant(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.listTlsProfiles] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::getTlsProfile(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                    std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    callback(Common::ok(TlsFingerprintService::findById(pathId(id, lang), requestTenant(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.getTlsProfile] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::createTlsProfile(const HttpRequestPtr& req,
                                       std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "name", lang);
    callback(Common::ok(TlsFingerprintService::create(*body, DbUtil::currentUserName(req), requestTenant(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.createTlsProfile] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::updateTlsProfile(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                       std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    TlsFingerprintService::update(pathId(id, lang), *body, DbUtil::currentUserName(req), requestTenant(req));
    Json::Value out(Json::objectValue);
    out["message"] = "更新成功";
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.updateTlsProfile] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::deleteTlsProfile(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                       std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:remove", lang);
    TlsFingerprintService::remove(pathId(id, lang), lang, requestTenant(req));
    Json::Value out(Json::objectValue);
    out["message"] = "删除成功";
    callback(Common::ok(out));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.deleteTlsProfile] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void ProxyController::testTlsProfile(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "biz:proxy:edit", lang);
    auto body = req->getJsonObject();
    if (!body || !(*body).isMember("host")) throw I18n::bizError("VALIDATION_FAILED", lang);
    std::string host = (*body)["host"].asString();
    int port = (*body).isMember("port") && (*body)["port"].isIntegral() ? (*body)["port"].asInt() : 443;
    bool hasProfileId = (*body).isMember("profileId") && (*body)["profileId"].isIntegral();
    long profileId = hasProfileId ? (*body)["profileId"].asInt64() : 0;
    callback(Common::ok(TlsFingerprintService::testProfile(host, port, profileId, hasProfileId, requestTenant(req))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[proxy.testTlsProfile] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
