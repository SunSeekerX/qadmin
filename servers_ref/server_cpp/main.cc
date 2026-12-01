// qadmin C++ (Drogon) 后端入口 — 登录垂直切片骨架
// 进程 TZ 强制 UTC（DB 存 UTC）；DB/Redis 连接来自 Env；worker 注册在事件循环就绪后启动

#include <drogon/drogon.h>

#include <netdb.h>
#include <arpa/inet.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "common/Env.h"
#include "modules/monitor/worker_stream.h"
#include "common/NestLog.h"
#include "common/CronUtil.h"
#include "common/RedisKeys.h"
#include "common/RedisUtil.h"
#include "modules/infra/ApiLogCapture.h"
#include "modules/infra/ApiLogService.h"
#include "modules/monitor/DiagProfileBus.h"
#include "modules/monitor/FrontendController.h"
#include "modules/monitor/JobService.h"
#include "modules_biz/proxy_pool/ProxyHealthService.h"
#include "modules_biz/proxy_pool/ProxyPoolService.h"
#include "modules_biz/proxy_pool/ProxyStressService.h"
#include "modules/monitor/ResourceMonitorService.h"
#include "modules/monitor/TrendSamplerService.h"
#include "worker/WorkerRegistry.h"

// cron 调度线程停止标志（独立线程跑 tick，避免阻塞 Drogon 事件循环——demo handler 会 sleep 10s）
static std::atomic<bool> g_cronStop{false};

namespace {
// 固定内置任务：资源采集（对齐 NestJS @Cron resource.* / Go cron_fixed.go）。锁 key 用 cronTrackerLock(name)
// trackWithLock：每分钟 tick 时到点任务抢锁，抢到才执行，跨后端互斥（多实例同跑仍仅执行一次）
struct FixedJob {
  std::string name;
  std::string cron;  // 标准 5 段，按业务时区触发
  std::function<void()> fn;
};

void runFixedJob(const FixedJob& job, long currentMinute) {
  if (!CronUtil::matchesMinute(CronUtil::normalize(job.cron), currentMinute * 60 + 59)) return;
  // 分钟桶 + tracker 锁：抢到才执行（SET NX PX120000，不释放靠 TTL 过期，对齐 trackWithLock）
  std::string lockKey = RedisKeys::cronTrackerLock(job.name) + ":" + std::to_string(currentMinute);
  if (!RedisUtil::setNxPx(lockKey, "1", 120000)) return;
  try {
    job.fn();
  } catch (const std::exception& e) {
    std::cerr << "[SystemCron] " << job.name << " 执行失败: " << e.what() << '\n';
  }
}
}  // namespace

// Drogon 的 createRedisClient 底层用 trantor::InetAddress，只接受 IP 字面量、不解析主机名
// （非法 IP 静默变成 0.0.0.0，导致连接失败刷屏且 getRedisClient() 拿不到 client）。
// DbClient 支持主机名而 RedisClient 不支持，故 Redis host 需在这里显式解析成 IP 再传入。
static std::string resolveHostToIp(const std::string& host) {
  // 已是点分 IPv4 直接返回
  struct in_addr tmp;
  if (inet_pton(AF_INET, host.c_str(), &tmp) == 1) return host;
  struct addrinfo hints{};
  hints.ai_family = AF_INET;  // Drogon Redis client 走 IPv4
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo* res = nullptr;
  if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) {
    std::cerr << "[redis] 主机名解析失败: " << host << '\n';
    std::exit(1);
  }
  char ip[INET_ADDRSTRLEN] = {0};
  auto* sin = reinterpret_cast<struct sockaddr_in*>(res->ai_addr);
  inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip));
  freeaddrinfo(res);
  return std::string(ip);
}

int main() {
  // 进程 TZ 恒 UTC（对齐契约：DB 存 UTC，业务时区仅用于显示/日界）
  setenv("TZ", "UTC", 1);
  tzset();

  // 统一日志 sink：先于 Env::get() 安装，使 Env 自身的配置错误日志(std::cerr)也走统一格式。
  // 时间戳先用默认业务时区(Asia/Shanghai)，Env 加载后再 setBizTimezone 切到配置值——
  // 刻意不在此刻取 Env（Env 构造期若打错误日志会回环 Env::get() 再入）。
  NestLog::install();

  const Env& env = Env::get();
  NestLog::setBizTimezone(env.bizTimezone.c_str());

  // Drogon/Trantor 框架日志（async 直写 fd，绕过上面的 std::cout/cerr sink）也纳入统一格式：
  // 包进 [C++] PID - time LEVEL [trantor] <原始行> 信封，按行内级别分流 stdout/stderr
  trantor::Logger::setOutputFunction(
      [](const char* msg, const uint64_t len) {
        bool toStderr = false;
        const char* level = NestLog::detectTrantorLevel(msg, len, toStderr);
        NestLog::writeFramework(level, "trantor", msg, len, toStderr);
      },
      []() {
        std::fflush(stdout);
        std::fflush(stderr);
      });

  // ===== DB 连接（Drogon DbClient，raw SQL）=====
  drogon::app().createDbClient("mysql", env.dbHost, static_cast<unsigned short>(env.dbPort),
                               env.dbDatabase, env.dbUser, env.dbPassword,
                               /*connNum*/ 4, /*filename*/ "", /*name*/ "default",
                               /*isFast*/ false, /*characterSet*/ "utf8mb4");

  // ===== Redis 连接（Drogon 自带 nosql client）=====
  // 签名: createRedisClient(ip, port, name, password, connNum, isFast, timeout, db)
  // isFast=false：创建普通共享 client，getRedisClient() 可跨线程同步调用（worker 注册/cron
  // tick 在自建线程与 queueInLoop 里同步用 Redis）。fast client 是 per-IO-thread、仅请求上下文可用，
  // 非 IO 线程 getRedisClient() 会返回 nullptr 导致段错误。
  // redisHost 先解析成 IP（Drogon Redis client 不解析主机名，见 resolveHostToIp）。
  drogon::app().createRedisClient(resolveHostToIp(env.redisHost), static_cast<unsigned short>(env.redisPort),
                                  "default", env.redisPassword, /*connNum*/ 2, false,
                                  /*timeout*/ -1.0, env.redisDb);

  drogon::app().addListener("0.0.0.0", static_cast<uint16_t>(env.serverPort));
  drogon::app().setLogLevel(env.isDev ? trantor::Logger::kDebug : trantor::Logger::kInfo);
  // 请求体框架层绝对上限（Drogon 累积 body 超此值即 413 拒、不缓冲整包，是真正的边界层）。
  // 取多文件 common/uploads 上限 20×20MB + 余量。【已知局限】Drogon 此设置是全局单值、不支持 per-path，
  // 故单文件端点(avatar/file/importData，语义 20MB)的「框架边界」仍是这个全局值，无法单独收敛到 20MB；
  // 这些端点的 20MB 是 handler 内 guardUploadSize/fileLength 的「语义层」限制（解析前早拒，防 multipart 放大），
  // 非框架边界层。[人工决策-2026-06-30 19:23:51] 用户选择保留 20×20 多文件契约，接受单文件端点框架边界=全局值的局限。
  drogon::app().setClientMaxBodySize(static_cast<size_t>(20) * 20 * 1024 * 1024 + 4 * 1024 * 1024);
  // Only the frontend ingestion handler opts into streaming; existing upload handlers keep their body contract.
  drogon::app().enableRequestStream();
  frontendMonitorInstallCors();

  // CORS：dev 反射任意 Origin（与 NestJS dev 行为一致）。生产应按 CORS_ORIGINS 收紧，见已知缺口
  drogon::app().registerPostHandlingAdvice(
      [](const drogon::HttpRequestPtr& req, const drogon::HttpResponsePtr& resp) {
        std::string origin = req->getHeader("origin");
        if (req->path() == "/api-cpp/monitor/frontend/events" && (req->method() == drogon::Post || req->method() == drogon::Options)) return;
        if (!origin.empty()) {
          resp->addHeader("Access-Control-Allow-Origin", origin);
          resp->addHeader("Access-Control-Allow-Credentials", "true");
          resp->addHeader("Access-Control-Allow-Headers",
                          "Content-Type, Authorization, tenant-id, Accept-Language");
          resp->addHeader("Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS");
        }
      });

  // 统一未匹配路由为 JSON 404 信封（对齐 NestJS：{code:404,msg}）。
  // 两处接管：① setDefaultHandler 覆盖「路径未注册」；② setCustomErrorHandler 覆盖框架错误码，
  // 其中 405（已注册路径 + 方法不匹配）在 NestJS 里也是 404，故一并归一为 404 JSON 信封。
  auto json404 = [](const drogon::HttpRequestPtr& req) {
    Json::Value root(Json::objectValue);
    root["code"] = 404;
    root["msg"] = std::string("Cannot ") + req->methodString() + " " + req->path();
    Json::StreamWriterBuilder wb;
    wb["indentation"] = "";
    auto resp = drogon::HttpResponse::newHttpResponse();
    resp->setStatusCode(drogon::k404NotFound);
    resp->setContentTypeCode(drogon::CT_APPLICATION_JSON);
    resp->setBody(Json::writeString(wb, root));
    return resp;
  };
  drogon::app().setDefaultHandler(
      [json404](const drogon::HttpRequestPtr& req,
                std::function<void(const drogon::HttpResponsePtr&)>&& callback) { callback(json404(req)); });
  drogon::app().setCustomErrorHandler(
      [json404](drogon::HttpStatusCode code, const drogon::HttpRequestPtr& req) -> drogon::HttpResponsePtr {
        // 405（方法不匹配）归一为 404 JSON，对齐 NestJS；其它框架错误码保持默认文本响应
        if (code == drogon::k405MethodNotAllowed || code == drogon::k404NotFound) return json404(req);
        auto resp = drogon::HttpResponse::newHttpResponse();
        resp->setStatusCode(code);
        return resp;
      });

  // API 访问日志采集：融入既有 advice 链（不重建中间件）
  // preRouting 打开始时间戳进 req attributes；postHandling 在响应产出后 record（fire-and-forget 落库）
  // 与上面 CORS postHandlingAdvice 并存，互不干扰；API_ACCESS_LOG_ENABLE=false 时整体跳过
  if (ApiLogCapture::enabled()) {
    drogon::app().registerPreRoutingAdvice([](const drogon::HttpRequestPtr& req) {
      double startMs = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now().time_since_epoch()).count();
      req->attributes()->insert("apiLogStartMs", startMs);
    });
    drogon::app().registerPostHandlingAdvice(
        [](const drogon::HttpRequestPtr& req, const drogon::HttpResponsePtr& resp) {
          if (!req->attributes()->find("apiLogStartMs")) return;
          double startMs = req->attributes()->get<double>("apiLogStartMs");
          ApiLogCapture::record(req, resp, startMs);
        });
  }

  // 事件循环就绪后启动 worker 注册 + 心跳 + 诊断采样总线订阅 + 资源冷启动采样 + 代理 Redis seed
  drogon::app().getLoop()->queueInLoop([] {
    WorkerRegistry::instance().start();
    DiagProfileBus::instance().start();
    ProxyStressService::instance().start();  // 压测跨 worker stop 信号订阅（psubscribe stress:stop:*）
    ResourceMonitorService::instance().warmRedisMemorySnapshot();
    // 代理池 Redis 配置 seed-if-absent（Redis 空时从 MySQL 种子，HSETNX 不覆盖共享 key）
    try {
      ProxyPoolService().seedRedisIfAbsent();
    } catch (const std::exception& e) {
      std::cerr << "[proxy] seed 失败: " << e.what() << '\n';
    }
  });

  // cron 调度：独立线程，对齐分钟边界后每 60s tick 一次（不放 Drogon loop，demo handler 会 sleep 10s 阻塞）
  // 跨后端分钟桶锁去重，多实例同跑也每分钟仅执行一次（命门契约见 JobService.h）
  // 资源采集固定任务（表大小每 6h / Redis 内存每 1h）也在此 tick，对齐 NestJS @Cron + Go cron_fixed
  std::thread([] {
    // 对齐到下一分钟边界（缩小与 NestJS @Cron 的触发偏差）
    auto now = std::chrono::system_clock::now();
    auto secs = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    std::this_thread::sleep_for(std::chrono::seconds(60 - secs % 60));
    // 资源固定任务表（cron 段对齐 NestJS resource.collectTableSizes/collectRedisMemory）
    const std::vector<FixedJob> fixedJobs = {
        {"resource.collectTableSizes", "15 */6 * * *",
         [] { ResourceMonitorService::instance().collectTableSizes(); }},
        {"resource.collectRedisMemory", "30 * * * *",
         [] { ResourceMonitorService::instance().collectRedisMemory(); }},
        // 代理池定时健康检查（每 2 分钟，对齐 NestJS @Cron('0 */2 * * * *')；cronEnabled=false 时内部跳过）
        // leader 选举锁（health_check_lock）跨后端互斥，多实例同跑仅一个执行
        {"proxy.healthCheck", "*/2 * * * *", [] {
           ProxyPoolService pool;
           ProxyHealthService(&pool).cronCheckAllProxies();
         }},
        // API 日志清理（每天 02:00，对齐 NestJS ApiLogCleanupJob）。0=关闭该类清理
        {"infra.apiLogCleanup", "0 2 * * *", [] {
           const Env& e = Env::get();
           auto daysAgoUtc = [](int days) {
             auto t = std::chrono::system_clock::now() - std::chrono::hours(24 * days);
             auto tt = std::chrono::system_clock::to_time_t(t);
             std::tm tm{};
             gmtime_r(&tt, &tm);
             char buf[20];
             std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
             return std::string(buf);
           };
           if (e.apiAccessLogRetentionDays > 0) {
             long n = ApiLogService::instance().cleanAccessBefore(daysAgoUtc(e.apiAccessLogRetentionDays));
             std::cout << "[apiLogCleanup] access deleted=" << n << '\n';
           }
           if (e.apiErrorLogRetentionDays > 0) {
             long n = ApiLogService::instance().cleanErrorBefore(daysAgoUtc(e.apiErrorLogRetentionDays));
             std::cout << "[apiLogCleanup] error deleted=" << n << '\n';
           }
         }},
    };
    while (!g_cronStop.load()) {
      try {
        JobService::instance().tick();
      } catch (const std::exception& e) {
        std::cerr << "[Job] tick 异常: " << e.what() << '\n';
      }
      long currentMinute = std::time(nullptr) / 60;
      for (const auto& job : fixedJobs) runFixedJob(job, currentMinute);
      // 分 60 次 1s 睡眠，关停时及时退出
      for (int i = 0; i < 60 && !g_cronStop.load(); ++i) std::this_thread::sleep_for(std::chrono::seconds(1));
    }
  }).detach();

  // 资源趋势采样：独立线程每 10s 采一个点（对齐 NestJS @Interval(10s) MonTrendSamplerService.sample）
  // 内部每 3 次写一次 Redis 快照供 worker/trends 跨端聚合；sample() 自身含 ~10ms sleep 测 lag
  std::thread([] {
    while (!g_cronStop.load()) {
      try {
        TrendSamplerService::instance().sample();
      } catch (const std::exception& e) {
        std::cerr << "[trend] sample 异常: " << e.what() << '\n';
      }
      for (int i = 0; i < 10 && !g_cronStop.load(); ++i) std::this_thread::sleep_for(std::chrono::seconds(1));
    }
  }).detach();

  // 优雅关停：停 cron 调度 + 注销 worker
  drogon::app().setTermSignalHandler([] {
    workerStreamFeed().stop();
    g_cronStop.store(true);
    WorkerRegistry::instance().deregister();
    drogon::app().quit();
  });

  // 启动 Banner（对齐 llysc/Go/Rust 多行彩色格式）
  auto bannerIp = [&]() -> std::string {
    char host[256] = {0};
    if (gethostname(host, sizeof(host) - 1) != 0) return "127.0.0.1";
    struct hostent *he = gethostbyname(host);
    if (!he || !he->h_addr_list[0]) return "127.0.0.1";
    return inet_ntoa(*reinterpret_cast<struct in_addr *>(he->h_addr_list[0]));
  }();
  auto bizTimeStr = [&]() -> std::string {
    time_t now = std::time(nullptr);
    char buf[64];
    setenv("TZ", env.bizTimezone.c_str(), 1);
    tzset();
    struct tm local;
    localtime_r(&now, &local);
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &local);
    setenv("TZ", "UTC", 1);
    tzset();
    return buf;
  }();
  std::cout << "\n"
            << "     \033[36m[PID " << getpid() << "] App running at:\033[0m\n"
            << "     - APP_ENV:  \033[32m" << env.appEnv << "\033[0m\n"
            << "     - Locale:   \033[32m" << [&]() { time_t t = std::time(nullptr); char b[64]; strftime(b, sizeof(b), "%Y-%m-%d %H:%M:%S %z", localtime(&t)); return std::string(b); }() << "\033[0m\n"
            << "     - 业务时区: \033[33m" << bizTimeStr << "\033[0m\n"
            << "     - Local:    \033[32mhttp://localhost:" << env.serverPort << env.apiGlobalPrefix << "/\033[0m\n"
            << "     - Network:  \033[32mhttp://" << bannerIp << ":" << env.serverPort << env.apiGlobalPrefix << "/\033[0m\n"
            << "\n";

  frontendMonitorStart();
  drogon::app().setIntSignalHandler([] { workerStreamFeed().stop(); drogon::app().quit(); });
  drogon::app().run();
  workerStreamFeed().stop();
  frontendMonitorStop();
  return 0;
}
