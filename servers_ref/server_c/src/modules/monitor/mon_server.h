// monitor 服务器资源信息构建（/proc 读取）。供 /monitor/server 端点与 dashboard 聚合复用
// 逐字对齐 NestJS mon_server.service.ts + server_go monitor_service.go(_linux)
#ifndef QADMIN_MON_SERVER_H
#define QADMIN_MON_SERVER_H

#include <cjson/cJSON.h>

// 构建 { cpu, mem, sys, sysFiles, node } 对象（调用方 cJSON_Delete）
// 含一次 ~200ms CPU 采样（两次读 /proc/stat 或 cgroup cpu.stat 求差）
cJSON *mon_server_build_info(void);

#endif
