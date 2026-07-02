// monitor worker 聚合构建（供 /monitor/worker/metrics 端点与 dashboard cluster 卡片复用）
// 单一真值源，避免 dashboard 与 worker 端点的聚合逻辑分叉
#ifndef QADMIN_MON_WORKER_H
#define QADMIN_MON_WORKER_H

#include <cjson/cJSON.h>

// 构建 { workers:[...], metrics:{wid:snap}, slots:{wid:{...}} }（调用方 cJSON_Delete）
// 聚合在线 worker 的 process 快照；C 端无 slots 概念，slots 计数恒 0
cJSON *mon_worker_build_metrics(void);

#endif
