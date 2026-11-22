// 代理健康检查 DB 层（biz_proxy 读 + 健康状态回写 + biz_proxy_config health_check 配置）
// 逐字对齐 NestJS proxy_health.service.ts + server_go proxy_health_service.go
// 与 db.c 共用同一连接 + 锁（db_internal.h）；用户输入一律 db_escape 转义防注入
#ifndef QADMIN_DB_PROXY_HEALTH_H
#define QADMIN_DB_PROXY_HEALTH_H

#include <stdbool.h>

// 代理基本信息（健康检查所需字段）
typedef struct {
  long id;
  long tenant_id;
  char name[128];
  char url[512];
} proxy_health_row_t;

// 启用状态（status=1）代理列表；tenant_id=-1 无隔离，-2 仅调度使用并按各 owner cron 开关筛选。
// 写入 out（最多 max），返回数量。
int db_proxy_health_list_enabled(long tenant_id, proxy_health_row_t *out, int max);

// 启用状态代理总数（leader 锁动态 TTL 估算用）
long db_proxy_health_count_enabled(long tenant_id);

// 按 id 查单个代理（任意状态），found 写是否命中。返回 row（未命中字段为空）
proxy_health_row_t db_proxy_health_get(long tenant_id, long id, bool *found);

// 健康检查配置：读 biz_proxy_config(config_key='health_check') 的 config_json.cronEnabled。
// 行缺失对齐 NestJS/Go 默认 cronEnabled=true；行存在但字段缺失同样默认 true
bool db_proxy_health_get_cron_enabled(long tenant_id);

// upsert biz_proxy_config(config_key='health_check')，写 config_json={"cronEnabled":bool}
// 成功返回 true
bool db_proxy_health_set_cron_enabled(long tenant_id, bool cron_enabled);

#endif
