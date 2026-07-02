// 服务器信息采集服务 — 对齐 NestJS mon_server.service / server_php ServerService
// 纯只读采集：/proc（CPU/内存/负载）+ statvfs（磁盘）+ gethostname/uname（系统）+ /proc/self（进程）
// 字段口径对齐 server_php：cpu{brand,cpuNum,physicalCores,used,sys,free} mem{total,used,free,usage}(GB串)
//   sys{computerName,osName,computerIp,osArch} sysFiles[{dirName,sysTypeName,typeName,total,free,used,usage}]
//   node{version,uptime,cwd,numGoroutine,loadAvg}
// 容器/Linux 内 /proc 可读；取不到给合理默认并 cerr 完整信息（不抛，监控端点不阻塞）

#pragma once

#include <json/json.h>

class ServerService {
 public:
  // 服务监控聚合 {cpu,mem,sys,sysFiles,node}（GET /monitor/server）
  static Json::Value getServerInfo();

  static Json::Value getCpu();
  static Json::Value getMem();
  static Json::Value getSys();
  static Json::Value getSysFiles();
  static Json::Value getNode();
  // 本进程运行秒数（dashboard process 段复用）
  static long uptimeSeconds();
};
