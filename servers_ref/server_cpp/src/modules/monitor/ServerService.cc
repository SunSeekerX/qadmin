#include "modules/monitor/ServerService.h"

#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {
// 真实文件系统类型白名单（对齐 Go/PHP realFsTypes，排除 tmpfs/proc/sysfs 等伪文件系统）
const std::set<std::string> kRealFsTypes = {"ext4", "ext3",  "ext2", "xfs",      "btrfs", "ntfs",
                                            "vfat", "fat32", "apfs", "hfs",      "hfsplus", "zfs",
                                            "ufs",  "jfs",   "reiserfs", "f2fs", "exfat", "9p"};

std::string readFile(const std::string& path) {
  std::ifstream f(path);
  if (!f) return "";
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

// GB 字符串（保留 2 位，对齐 NestJS toFixed(2)）
std::string toGb(double bytes) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.2f", bytes / (1024.0 * 1024.0 * 1024.0));
  return buf;
}

std::string fixed2(double v) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.2f", v);
  return buf;
}

std::vector<std::string> splitWs(const std::string& s) {
  std::vector<std::string> out;
  std::istringstream iss(s);
  std::string tok;
  while (iss >> tok) out.push_back(tok);
  return out;
}

// 读 /proc/stat 首行 cpu 累计：返回 [user(含nice), sys, idle(含iowait), total]
std::array<long long, 4> readCpuStat() {
  std::string raw = readFile("/proc/stat");
  if (raw.empty()) return {0, 0, 0, 1};
  std::string line = raw.substr(0, raw.find('\n'));
  auto fields = splitWs(line);
  if (fields.size() < 5 || fields[0] != "cpu") return {0, 0, 0, 1};
  std::vector<long long> vals;
  for (size_t i = 1; i < fields.size(); ++i) {
    try {
      vals.push_back(std::stoll(fields[i]));
    } catch (...) {
      vals.push_back(0);
    }
  }
  long long total = 0;
  for (auto v : vals) total += v;
  long long user = vals[0] + (vals.size() > 1 ? vals[1] : 0);
  long long sys = vals.size() > 2 ? vals[2] : 0;
  long long idle = (vals.size() > 3 ? vals[3] : 0) + (vals.size() > 4 ? vals[4] : 0);
  return {user, sys, idle, total};
}

int cpuCount() {
  std::string raw = readFile("/proc/cpuinfo");
  int count = 0;
  std::istringstream iss(raw);
  std::string line;
  while (std::getline(iss, line))
    if (line.rfind("processor", 0) == 0) count++;
  return count > 0 ? count : 1;
}

std::string cpuBrand() {
  std::string raw = readFile("/proc/cpuinfo");
  std::istringstream iss(raw);
  std::string line;
  while (std::getline(iss, line)) {
    if (line.rfind("model name", 0) == 0) {
      auto colon = line.find(':');
      if (colon != std::string::npos) {
        std::string v = line.substr(colon + 1);
        size_t b = v.find_first_not_of(" \t");
        size_t e = v.find_last_not_of(" \t\r");
        if (b != std::string::npos) return v.substr(b, e - b + 1);
      }
    }
  }
  return "Unknown";
}

// 挂载点深度（非空段数）
int mountDepth(const std::string& path) {
  int d = 0;
  for (size_t i = 0; i < path.size();) {
    if (path[i] == '/') {
      ++i;
      continue;
    }
    ++d;
    i = path.find('/', i);
    if (i == std::string::npos) break;
  }
  return d;
}

bool preferMount(const std::string& a, const std::string& b) {
  int da = mountDepth(a), db = mountDepth(b);
  return da != db ? da < db : a < b;
}

// /proc/mounts 八进制转义还原（\040 空格等）
std::string unescapeMount(const std::string& v) {
  if (v.find('\\') == std::string::npos) return v;
  std::string out;
  for (size_t i = 0; i < v.size();) {
    if (v[i] == '\\' && i + 3 < v.size() && v[i + 1] >= '0' && v[i + 1] <= '7' && v[i + 2] >= '0' &&
        v[i + 2] <= '7' && v[i + 3] >= '0' && v[i + 3] <= '7') {
      out.push_back(static_cast<char>(((v[i + 1] - '0') << 6) | ((v[i + 2] - '0') << 3) | (v[i + 3] - '0')));
      i += 4;
      continue;
    }
    out.push_back(v[i++]);
  }
  return out;
}

Json::Value diskEntry(const std::string& dirName, const std::string& mountPoint, const std::string& fsType) {
  struct statvfs st {};
  if (statvfs(mountPoint.c_str(), &st) != 0) return Json::Value(Json::nullValue);
  double total = static_cast<double>(st.f_blocks) * st.f_frsize;
  double freeB = static_cast<double>(st.f_bavail) * st.f_frsize;
  double used = total - freeB;
  double usage = total > 0 ? used / total * 100.0 : 0.0;
  Json::Value o(Json::objectValue);
  o["dirName"] = dirName;
  o["sysTypeName"] = fsType;
  o["typeName"] = mountPoint;
  o["total"] = toGb(total);
  o["free"] = toGb(freeB);
  o["used"] = toGb(used);
  o["usage"] = fixed2(usage);
  return o;
}

std::string localIp() {
  // gethostname 反查（够用；不引入额外网卡探测依赖）
  char host[256] = {0};
  if (gethostname(host, sizeof(host) - 1) != 0) return "127.0.0.1";
  return std::string(host);
}
}  // namespace

Json::Value ServerService::getCpu() {
  auto a = readCpuStat();
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  auto b = readCpuStat();
  double dt = static_cast<double>(b[3] - a[3]);
  double used = 0, sys = 0, idle = 100;
  if (dt > 0) {
    used = (b[0] - a[0]) / dt * 100.0;
    sys = (b[1] - a[1]) / dt * 100.0;
    idle = (b[2] - a[2]) / dt * 100.0;
  }
  int n = cpuCount();
  Json::Value o(Json::objectValue);
  o["brand"] = cpuBrand();
  o["cpuNum"] = n;
  o["physicalCores"] = n;
  o["used"] = fixed2(used);
  o["sys"] = fixed2(sys);
  o["free"] = fixed2(idle);
  return o;
}

Json::Value ServerService::getMem() {
  std::string raw = readFile("/proc/meminfo");
  long long total = 0, freeB = 0, available = 0;
  std::istringstream iss(raw);
  std::string line;
  while (std::getline(iss, line)) {
    auto fields = splitWs(line);
    if (fields.size() < 2) continue;
    long long val = 0;
    try {
      val = std::stoll(fields[1]) * 1024;
    } catch (...) {
      continue;
    }
    if (fields[0] == "MemTotal:")
      total = val;
    else if (fields[0] == "MemFree:")
      freeB = val;
    else if (fields[0] == "MemAvailable:")
      available = val;
  }
  long long used = total - available;
  double usage = total > 0 ? static_cast<double>(used) / total * 100.0 : 0.0;
  Json::Value o(Json::objectValue);
  o["total"] = toGb(static_cast<double>(total));
  o["used"] = toGb(static_cast<double>(used));
  o["free"] = toGb(static_cast<double>(freeB));
  o["usage"] = fixed2(usage);
  return o;
}

Json::Value ServerService::getSys() {
  Json::Value o(Json::objectValue);
  char host[256] = {0};
  gethostname(host, sizeof(host) - 1);
  o["computerName"] = std::string(host);
  struct utsname uts {};
  std::string osName = "linux", arch = "";
  if (uname(&uts) == 0) {
    osName = uts.sysname;
    std::transform(osName.begin(), osName.end(), osName.begin(), ::tolower);
    arch = uts.machine;
  }
  o["osName"] = osName;
  o["computerIp"] = localIp();
  o["osArch"] = arch;
  return o;
}

Json::Value ServerService::getSysFiles() {
  // device -> {mountPoint,fsType}，按设备聚合取最浅挂载点
  std::vector<std::pair<std::string, std::pair<std::string, std::string>>> best;
  auto findBest = [&](const std::string& dev) -> std::pair<std::string, std::string>* {
    for (auto& e : best)
      if (e.first == dev) return &e.second;
    return nullptr;
  };

  std::string raw = readFile("/proc/mounts");
  std::istringstream iss(raw);
  std::string line;
  while (std::getline(iss, line)) {
    auto fields = splitWs(line);
    if (fields.size() < 3) continue;
    std::string device = unescapeMount(fields[0]);
    std::string mountPoint = unescapeMount(fields[1]);
    std::string fsType = fields[2];
    std::string fsLower = fsType;
    std::transform(fsLower.begin(), fsLower.end(), fsLower.begin(), ::tolower);
    if (!kRealFsTypes.count(fsLower)) continue;
    struct statvfs probe {};
    if (statvfs(mountPoint.c_str(), &probe) != 0) continue;  // 挂载点不可访问（含单文件 bind mount）排除
    auto* prev = findBest(device);
    if (!prev)
      best.emplace_back(device, std::make_pair(mountPoint, fsType));
    else if (preferMount(mountPoint, prev->first))
      *prev = std::make_pair(mountPoint, fsType);
  }

  // 设备名排序，保证多设备时返回顺序稳定（对齐 Go sort.Strings）
  std::sort(best.begin(), best.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
  Json::Value rows(Json::arrayValue);
  for (const auto& e : best) {
    Json::Value entry = diskEntry(e.first, e.second.first, e.second.second);
    if (!entry.isNull()) rows.append(entry);
  }
  // 兜底：无任何真实盘时取根分区（对齐 Go/PHP fallback）
  if (rows.empty()) {
    Json::Value entry = diskEntry("/", "/", "rootfs");
    if (!entry.isNull()) rows.append(entry);
  }
  return rows;
}

long ServerService::uptimeSeconds() {
  std::string statRaw = readFile("/proc/self/stat");
  std::string uptimeRaw = readFile("/proc/uptime");
  if (statRaw.empty() || uptimeRaw.empty()) return 0;
  // comm 含空格，从末尾右括号后切
  auto rparen = statRaw.rfind(')');
  std::string rest = rparen == std::string::npos ? statRaw : statRaw.substr(rparen + 1);
  auto fields = splitWs(rest);
  // 切掉 comm 后字段从 state(idx0) 起，starttime 原第 22 字段 -> idx 19
  double startTicks = 0;
  if (fields.size() > 19) {
    try {
      startTicks = std::stod(fields[19]);
    } catch (...) {
      startTicks = 0;
    }
  }
  double clkTck = static_cast<double>(sysconf(_SC_CLK_TCK));
  if (clkTck <= 0) clkTck = 100.0;
  double sysUptime = 0;
  try {
    sysUptime = std::stod(splitWs(uptimeRaw)[0]);
  } catch (...) {
    return 0;
  }
  double proc = sysUptime - startTicks / clkTck;
  return proc > 0 ? static_cast<long>(proc) : 0;
}

Json::Value ServerService::getNode() {
  long uptime = uptimeSeconds();
  long days = uptime / 86400;
  long hours = (uptime % 86400) / 3600;
  long minutes = (uptime % 3600) / 60;
  Json::Value o(Json::objectValue);
  o["version"] = "C++/Drogon";
  o["uptime"] = std::to_string(days) + "天" + std::to_string(hours) + "小时" + std::to_string(minutes) + "分钟";
  char cwd[4096] = {0};
  o["cwd"] = getcwd(cwd, sizeof(cwd)) ? std::string(cwd) : "";
  o["numGoroutine"] = 0;
  // loadAvg（前三列，缺失 0）
  Json::Value load(Json::arrayValue);
  double la[3] = {0, 0, 0};
  if (getloadavg(la, 3) == 3) {
    for (double v : la) load.append(v);
  } else {
    for (int i = 0; i < 3; ++i) load.append(0.0);
  }
  o["loadAvg"] = load;
  return o;
}

Json::Value ServerService::getServerInfo() {
  Json::Value o(Json::objectValue);
  o["cpu"] = getCpu();
  o["mem"] = getMem();
  o["sys"] = getSys();
  o["sysFiles"] = getSysFiles();
  o["node"] = getNode();
  return o;
}
