#pragma once

#include <drogon/HttpRequest.h>
#include <drogon/HttpResponse.h>
#include <json/json.h>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class WorkerStreamFeed {
 public:
  using Collect = std::function<Json::Value()>;
  using Authorize = std::function<bool(const drogon::HttpRequestPtr&)>;
  WorkerStreamFeed(Collect collect, Authorize authorize);
  ~WorkerStreamFeed();
  void add(const drogon::HttpRequestPtr& request, drogon::ResponseStreamPtr stream);
  void stop();

 private:
  struct Client {
    drogon::HttpRequestPtr request;
    drogon::ResponseStreamPtr stream;
    std::string previous;
    std::chrono::steady_clock::time_point lastSent;
  };
  void run();
  Collect collect_;
  Authorize authorize_;
  std::mutex mutex_;
  std::condition_variable changed_;
  std::vector<std::shared_ptr<Client>> clients_;
  std::thread thread_;
  bool stopped_ = false;
  unsigned long generation_ = 0;
};

WorkerStreamFeed& workerStreamFeed();
