#include "modules/monitor/worker_stream.h"

#include <algorithm>
#include <iostream>
#include <trantor/net/TcpConnection.h>

#include "common/Authz.h"
#include "common/Common.h"
#include "modules/login/JwtAuthFilter.h"
#include "modules/monitor/WorkerQueryService.h"

WorkerStreamFeed::WorkerStreamFeed(Collect collect, Authorize authorize)
    : collect_(std::move(collect)), authorize_(std::move(authorize)) {}

WorkerStreamFeed::~WorkerStreamFeed() { stop(); }

void WorkerStreamFeed::add(const drogon::HttpRequestPtr& request, drogon::ResponseStreamPtr stream) {
  if (auto connection = request->getConnectionPtr().lock()) {
    // 与客户端事件解析上限一致，慢连接断开重连补快照，避免传输缓冲无限积累。
    connection->setHighWaterMarkCallback([](const trantor::TcpConnectionPtr& connection, size_t) { connection->forceClose(); }, 4 * 1024 * 1024);
  }
  auto client = std::make_shared<Client>();
  client->request = request;
  client->stream = std::move(stream);
  client->lastSent = std::chrono::steady_clock::now();
  std::lock_guard<std::mutex> lock(mutex_);
  if (stopped_) { client->stream->close(); return; }
  clients_.push_back(client);
  generation_++;
  if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
  changed_.notify_all();
}

void WorkerStreamFeed::stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopped_ = true;
    changed_.notify_all();
  }
  if (thread_.joinable()) thread_.join();
}

void WorkerStreamFeed::run() {
  using Clock = std::chrono::steady_clock;
  auto nextSample = Clock::time_point{};
  std::string latest;
  std::unique_lock<std::mutex> lock(mutex_);
  while (!stopped_) {
    if (clients_.empty()) {
      latest.clear();
      nextSample = Clock::time_point{};
      changed_.wait(lock, [this] { return stopped_ || !clients_.empty(); });
      if (stopped_) break;
    }
    const auto generation = generation_;
    const auto clients = clients_;
    lock.unlock();
    if (Clock::now() >= nextSample) {
      try {
        Json::Value data(Json::objectValue);
        data["cluster"] = collect_();
        Json::StreamWriterBuilder writer;
        writer["indentation"] = "";
        latest = Json::writeString(writer, data);
      } catch (const std::exception& error) {
        std::cerr << "[worker-stream] collect failed: " << error.what() << '\n';
        latest.clear();
      }
      nextSample = Clock::now() + std::chrono::seconds(5);
    }
    std::vector<std::shared_ptr<Client>> finished;
    for (const auto& client : clients) {
      try {
        const auto connection = client->request->getConnectionPtr().lock();
        if (!connection || connection->disconnected() || latest.empty() || !authorize_(client->request)) {
          client->stream->close();
          finished.push_back(client);
          continue;
        }
        bool sent = true;
        if (client->previous != latest) {
          sent = client->stream->send(std::string("event: ") + (client->previous.empty() ? "snapshot" : "patch") + "\ndata: " + latest + "\n\n");
          client->previous = latest;
          client->lastSent = Clock::now();
        } else if (Clock::now() - client->lastSent >= std::chrono::seconds(15)) {
          sent = client->stream->send(": heartbeat\n\n");
          client->lastSent = Clock::now();
        }
        if (!sent) { client->stream->close(); finished.push_back(client); }
      } catch (const std::exception& error) {
        std::cerr << "[worker-stream] session check failed: " << error.what() << '\n';
        client->stream->close();
        finished.push_back(client);
      }
    }
    lock.lock();
    clients_.erase(std::remove_if(clients_.begin(), clients_.end(), [&](const auto& client) {
      return std::find(finished.begin(), finished.end(), client) != finished.end();
    }), clients_.end());
    if (!stopped_ && !clients_.empty())
      changed_.wait_until(lock, nextSample, [this, generation] { return stopped_ || generation_ != generation; });
  }
  for (const auto& client : clients_) client->stream->close();
  clients_.clear();
}

WorkerStreamFeed& workerStreamFeed() {
  static WorkerStreamFeed feed(
      [] { return WorkerQueryService().getAllWorkerMetrics(); },
      [](const drogon::HttpRequestPtr& request) {
        bool authenticated = false;
        JwtAuthFilter().doFilter(request, [](const drogon::HttpResponsePtr&) {}, [&authenticated] { authenticated = true; });
        if (!authenticated) return false;
        Authz::checkPermission(request, "monitor:resource:list", Common::reqLang(request));
        return true;
      });
  return feed;
}
