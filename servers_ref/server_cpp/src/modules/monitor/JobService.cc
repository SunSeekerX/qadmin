#include "modules/monitor/JobService.h"

#include <drogon/drogon.h>

#include <chrono>
#include <cstdint>
#include <random>
#include <thread>

#include "common/CronUtil.h"
#include "common/Env.h"
#include "common/I18nCatalog.h"
#include "common/RedisKeys.h"
#include "common/RedisUtil.h"
#include "common/TimeUtil.h"
#include "common/DbUtil.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace {
std::string js(const Json::Value& b, const char* k, const std::string& def = "") {
  return b.isMember(k) && !b[k].isNull() ? b[k].asString() : def;
}
long ji(const Json::Value& b, const char* k, long def = 0) {
  // 前端可能传字符串型数字
  if (!b.isMember(k) || b[k].isNull()) return def;
  if (b[k].isString()) {
    try {
      return std::stol(b[k].asString());
    } catch (...) {
      return def;
    }
  }
  return b[k].asInt64();
}

// 16 字节随机 owner token（对齐 DistributedLockService.generateToken）
std::string genToken() {
  static thread_local std::mt19937_64 rng(
      std::chrono::steady_clock::now().time_since_epoch().count() ^ reinterpret_cast<uintptr_t>(&rng));
  std::uniform_int_distribution<int> dist(0, 15);
  static const char* hex = "0123456789abcdef";
  std::string s;
  s.reserve(32);
  for (int i = 0; i < 32; ++i) s.push_back(hex[dist(rng)]);
  return s;
}

std::string strCol(const Row& row, const char* col) {
  return row[col].isNull() ? "" : row[col].as<std::string>();
}

// sys_job 行 → JSON（CRUD 列表 + tick 内部共用）
Json::Value jobRow(const Row& row) {
  Json::Value o(Json::objectValue);
  o["jobId"] = row["job_id"].as<long>();
  o["jobName"] = strCol(row, "job_name");
  o["jobGroup"] = strCol(row, "job_group");
  o["invokeTarget"] = strCol(row, "invoke_target");
  o["cronExpression"] = strCol(row, "cron_expression");
  o["misfirePolicy"] = strCol(row, "misfire_policy");
  o["concurrent"] = strCol(row, "concurrent");
  o["status"] = strCol(row, "status");
  o["tenantScope"] = strCol(row, "tenant_scope");
  o["remark"] = strCol(row, "remark");
  o["createBy"] = strCol(row, "create_by");
  o["updateBy"] = strCol(row, "update_by");
  o["createTime"] = strCol(row, "create_time");
  o["updateTime"] = strCol(row, "update_time");
  return o;
}

Json::Value jobLogRow(const Row& row) {
  Json::Value o(Json::objectValue);
  o["jobLogId"] = row["job_log_id"].as<long>();
  o["jobName"] = strCol(row, "job_name");
  o["jobGroup"] = strCol(row, "job_group");
  o["invokeTarget"] = strCol(row, "invoke_target");
  o["jobMessage"] = strCol(row, "job_message");
  o["status"] = strCol(row, "status");
  o["exceptionInfo"] = strCol(row, "exception_info");
  o["createTime"] = strCol(row, "create_time");
  return o;
}

// 调度日志写入
void addJobLog(const std::string& jobName, const std::string& jobGroup, const std::string& invokeTarget,
               const std::string& jobMessage, const std::string& status, const std::string& exceptionInfo) {
  DbUtil::db()->execSqlSync(
      "INSERT INTO mon_job_log (job_name, job_group, invoke_target, job_message, status, exception_info, create_time) "
      "VALUES (?, ?, ?, ?, ?, ?, ?)",
      jobName, jobGroup, invokeTarget, jobMessage, status, exceptionInfo, DbUtil::utcNow());
}
}  // namespace

JobService::JobService() {
  // 内置 demo handler（移植 NestJS/Go demo，纯演示无副作用）
  handlers_["demo"] = [] {
    std::cout << "demo 定时任务执行 " << DbUtil::utcNow() << " UTC\n";
    std::this_thread::sleep_for(std::chrono::seconds(10));
  };
}

void JobService::registerHandler(const std::string& name, std::function<void()> fn) {
  std::lock_guard<std::mutex> lock(handlersMu_);
  handlers_[name] = std::move(fn);
}

bool JobService::hasHandler(const std::string& name) {
  std::lock_guard<std::mutex> lock(handlersMu_);
  return handlers_.count(name) > 0;
}

std::function<void()> JobService::getHandler(const std::string& name) {
  std::lock_guard<std::mutex> lock(handlersMu_);
  auto it = handlers_.find(name);
  return it == handlers_.end() ? nullptr : it->second;
}

// ========== 调度循环 ==========

void JobService::tick() {
  long currentMinute = std::time(nullptr) / 60;
  // 查启用任务（status='0'），不分页
  Result r = DbUtil::db()->execSqlSync("SELECT * FROM sys_job WHERE status = '0' ORDER BY create_time ASC");
  for (const auto& row : r) {
    Json::Value job = jobRow(row);
    long jobId = job["jobId"].asInt64();
    std::string misfire = job["misfirePolicy"].asString();
    if (misfire.empty()) misfire = "3";
    auto buckets = dueMinuteBuckets(jobId, job["cronExpression"].asString(), currentMinute, misfire);
    if (buckets.empty()) continue;
    auto handler = getHandler(job["invokeTarget"].asString());
    if (!handler) continue;  // 本端未实现该 handler，交给实现了的后端
    for (long bucket : buckets) {
      // 锁 key = qadmin:lock:cron:{jobId}:{minuteBucket}，SET NX PX90000，不释放靠 TTL 过期
      if (!RedisUtil::setNxPx(RedisKeys::cronLock(jobId, bucket), genToken(), kWindowLockTtlMs)) continue;
      runJob(job, handler);
    }
    RedisUtil::set(RedisKeys::cronLastTickMinute(jobId), std::to_string(currentMinute));
  }
}

std::vector<long> JobService::dueMinuteBuckets(long jobId, const std::string& expr, long currentMinute,
                                               const std::string& misfirePolicy) {
  std::string expr5 = CronUtil::normalize(expr);
  auto stored = RedisUtil::get(RedisKeys::cronLastTickMinute(jobId));
  long lastTick = -1;
  if (stored) {
    try {
      lastTick = std::stol(*stored);
    } catch (...) {
      lastTick = -1;
    }
  }
  long startMinute = currentMinute;
  if (lastTick >= 0) {
    startMinute = lastTick + 1;
    if (startMinute < 0) startMinute = 0;
    long floor = currentMinute - kMaxBackfillMins;
    if (startMinute < floor) startMinute = floor;  // 安全边界：限制回溯量
  }
  std::vector<long> missed;
  for (long bucket = startMinute; bucket < currentMinute; ++bucket) {
    if (CronUtil::matchesMinute(expr5, bucket * 60 + 59)) missed.push_back(bucket);
  }
  bool currentDue = CronUtil::matchesMinute(expr5, currentMinute * 60 + 59);
  if (misfirePolicy == "1") {
    if (currentDue) missed.push_back(currentMinute);
    return missed;
  }
  if (misfirePolicy == "2") {
    if (!missed.empty()) return {missed.back()};
    if (currentDue) return {currentMinute};
    return {};
  }
  // "3"
  if (currentDue) return {currentMinute};
  return {};
}

bool JobService::runJob(const Json::Value& job, const std::function<void()>& handler) {
  std::string jobName = job["jobName"].asString();
  std::string jobGroup = job["jobGroup"].asString();
  std::string invokeTarget = job["invokeTarget"].asString();
  std::string concurrent = job["concurrent"].asString();
  long jobId = job["jobId"].asInt64();

  std::string message, status = "0", exceptionInfo;
  try {
    if (concurrent == "1") {
      // 禁止并发：抢运行锁，正在运行则跳过（对齐 NestJS withLock(runLockKey)）
      std::string runLockKey = RedisKeys::cronRunLock(jobId);
      std::string token = genToken();
      if (!RedisUtil::setNxPx(runLockKey, token, kRunLockTtlMs)) return false;  // 已在别处运行
      try {
        handler();
      } catch (...) {
        RedisUtil::delIfEq(runLockKey, token);
        throw;
      }
      RedisUtil::delIfEq(runLockKey, token);
    } else {
      handler();
    }
    message = "执行成功";
  } catch (const std::exception& e) {
    std::cerr << "[Job] " << jobName << " 执行失败: " << e.what() << '\n';
    message = "执行失败了";
    exceptionInfo = e.what();
    status = "1";
  }
  addJobLog(jobName, jobGroup, invokeTarget, message, status, exceptionInfo);
  return true;
}

void JobService::once(long jobId, const std::string& lang) {
  Json::Value job = oneJob(jobId);
  if (job.isNull()) throw I18n::bizError("NOT_FOUND", lang);
  auto handler = getHandler(job["invokeTarget"].asString());
  if (!handler) throw ApiException("该任务的 handler 未注册，无法执行", 500);
  if (!runJob(job, handler)) throw ApiException("任务仍在运行，已按禁止并发策略跳过", 500);
}

void JobService::analysisInvokeTarget(const std::string& invokeTarget, const std::string& lang) {
  if (!hasHandler(invokeTarget)) throw ApiException("调用目标未注册: " + invokeTarget, 500);
}

// ========== CRUD ==========

void JobService::addJob(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  std::string invokeTarget = js(body, "invokeTarget");
  analysisInvokeTarget(invokeTarget, lang);
  std::string now = DbUtil::utcNow();
  DbUtil::db()->execSqlSync(
      "INSERT INTO sys_job (job_name, job_group, invoke_target, cron_expression, misfire_policy, concurrent, status, "
      "tenant_scope, remark, create_by, update_by, create_time, update_time) "
      "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
      js(body, "jobName"), js(body, "jobGroup", "DEFAULT"), invokeTarget, js(body, "cronExpression"),
      js(body, "misfirePolicy", "3"), js(body, "concurrent", "1"), js(body, "status", "0"),
      js(body, "tenantScope", "0"), js(body, "remark"), userName, userName, now, now);
}

void JobService::updateJob(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  std::string invokeTarget = js(body, "invokeTarget");
  analysisInvokeTarget(invokeTarget, lang);
  DbUtil::db()->execSqlSync(
      "UPDATE sys_job SET job_name=?, job_group=?, invoke_target=?, cron_expression=?, misfire_policy=?, "
      "concurrent=?, status=?, tenant_scope=?, remark=?, update_by=?, update_time=? WHERE job_id=?",
      js(body, "jobName"), js(body, "jobGroup", "DEFAULT"), invokeTarget, js(body, "cronExpression"),
      js(body, "misfirePolicy", "3"), js(body, "concurrent", "1"), js(body, "status", "0"),
      js(body, "tenantScope", "0"), js(body, "remark"), userName, DbUtil::utcNow(), ji(body, "jobId"));
}

Json::Value JobService::jobList(const std::string& jobName, const std::string& jobGroup, const std::string& status,
                                long skip, long take) {
  std::string where = "1=1";
  if (!jobName.empty()) where += " AND job_name LIKE " + DbUtil::quote("%" + jobName + "%");
  if (!jobGroup.empty()) where += " AND job_group = " + DbUtil::quote(jobGroup);
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM sys_job WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql = "SELECT * FROM sys_job WHERE " + where + " ORDER BY create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(jobRow(row));
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

Json::Value JobService::oneJob(long jobId) {
  Result r = DbUtil::db()->execSqlSync("SELECT * FROM sys_job WHERE job_id = ?", jobId);
  if (r.empty()) return Json::Value(Json::nullValue);
  return jobRow(r[0]);
}

void JobService::deleteJob(const std::vector<long>& jobIds) {
  if (jobIds.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM sys_job WHERE job_id IN (" + DbUtil::joinIds(jobIds) + ")");
}

void JobService::changeStatus(long jobId, const std::string& status, const std::string& updateBy) {
  DbUtil::db()->execSqlSync("UPDATE sys_job SET status=?, update_by=?, update_time=? WHERE job_id=?", status, updateBy,
                            DbUtil::utcNow(), jobId);
}

// ========== 调度日志 ==========

Json::Value JobService::jobLogList(const std::string& jobName, const std::string& jobGroup, const std::string& status,
                                   const std::string& beginTime, const std::string& endTime, long skip, long take) {
  std::string where = "1=1";
  if (!jobName.empty()) where += " AND job_name LIKE " + DbUtil::quote("%" + jobName + "%");
  if (!jobGroup.empty()) where += " AND job_group = " + DbUtil::quote(jobGroup);
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);
  std::string lo, hi;
  if (!beginTime.empty() && TimeUtil::bizBeginToUtc(beginTime, lo))
    where += " AND create_time >= " + DbUtil::quote(lo);
  if (!endTime.empty() && TimeUtil::bizEndInclusiveToUtc(endTime, hi))
    where += " AND create_time <= " + DbUtil::quote(hi);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM mon_job_log WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql = "SELECT * FROM mon_job_log WHERE " + where + " ORDER BY create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(jobLogRow(row));
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

void JobService::deleteJobLog(const std::vector<long>& jobLogIds) {
  if (jobLogIds.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM mon_job_log WHERE job_log_id IN (" + DbUtil::joinIds(jobLogIds) + ")");
}

void JobService::cleanJobLog() { DbUtil::db()->execSqlSync("DELETE FROM mon_job_log"); }
