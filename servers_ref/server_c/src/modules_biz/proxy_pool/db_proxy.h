// 代理池 biz_proxy / biz_proxy_group / biz_proxy_group_rel / biz_proxy_config CRUD（db_proxy.c 落地）
// 列名/逻辑逐字对齐 NestJS proxy_pool.service.ts；与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）
// 硬删除（无 del_flag）；按 tenant_id 隔离；用户输入一律 db_escape 转义
//
// 写路径（create/update/delete/分组操作）落库后调 db_proxy_sync_redis() 全量重建路由态：
//   HSET qadmin:proxy:configs / qadmin:proxy:groups + 重建 qadmin:proxy:group:members:{gid}
//   + INCR qadmin:proxy:route:version + PUBLISH qadmin:proxy:config-changed（跨后端 reload 契约）
#ifndef QADMIN_DB_PROXY_H
#define QADMIN_DB_PROXY_H

#include <stdbool.h>
#include "common/db_rbac.h"  // db_result_t

// ========== 代理 CRUD ==========

// 代理列表分页：name(Like)/status(=)/isHealthy(=)，order by id DESC。
// page_num/page_size 任一>0 时分页，否则返回全部。返回 { rows, total } data JSON；调用方 free
char *db_proxy_list_json(long tenant_id, const char *name, const char *status, const char *is_healthy,
                         int page_num, int page_size);

// 单代理详情（findById），返回 data JSON（不存在返回 "null"）；调用方 free
char *db_proxy_one_json(long tenant_id, long id);

// 新增代理：name/url 必填；base_weight/tier/transport_config(JSON 串,可空)/
// expires_at(业务时区时间串,空串=不设)/fallback_mode/backup_proxy_id(<=0=NULL)/expiry_warn_days
// 落 create_by/update_by + 时间。out.affected=新增主键
db_result_t db_proxy_create(long tenant_id, const char *name, const char *url, const long *base_weight,
                            const long *tier, const char *transport_config_json,
                            const char *expires_at_biz, const char *fallback_mode,
                            const long *backup_proxy_id, const long *expiry_warn_days,
                            const char *cu_by);

// 编辑代理：传 NULL 的字段不更新；transport_config_json 传 "" 表清空(NULL)，非空表设值
// expires_at_biz 传 "" 表清除到期(NULL)，非空表设值；has_* 标记是否参与更新
db_result_t db_proxy_update(long tenant_id, long id, const char *name, const char *url, const long *status,
                            const long *base_weight, const long *tier,
                            bool has_transport, const char *transport_config_json,
                            bool has_expires, const char *expires_at_biz,
                            const char *fallback_mode, bool has_backup, const long *backup_proxy_id,
                            const long *expiry_warn_days, const char *update_by);

// 删除代理（硬删 + 删关联）。调用方应已持分组写锁
db_result_t db_proxy_delete(long tenant_id, long id);

// 批量删除代理（硬删 + 删关联，IN(...) 一条 SQL）。调用方应已持分组写锁
db_result_t db_proxy_delete_many(long tenant_id, const long *ids, int count);

// 批量创建代理（仅 name/url，其余列用 DB 默认；URL 校验由 handler 负责）。
// names/urls 为长度 count 的并行数组（已校验）；out_ids 写回新建主键（调用方提供容量>=count）。
// 一条批量 INSERT；out.affected=created 数。对齐 NestJS createMany 的落库段
db_result_t db_proxy_create_many(long tenant_id, const char *const *names, const char *const *urls,
                                 int count, long *out_ids);

// ========== 分组 ==========

// 分组列表 order by sort ASC, id ASC。返回 { rows } 形态 data JSON；调用方 free
char *db_proxy_group_list_json(long tenant_id);

// 新增分组：name 必填；description/status/sort/transport_config_json(可空)。out.affected=新增主键
db_result_t db_proxy_group_create(long tenant_id, const char *name, const char *description, const long *status,
                                  const long *sort, const char *transport_config_json,
                                  const char *cu_by);

// 编辑分组：NULL 字段不更新；has_transport 标记 transport_config 是否参与（""=清空）
db_result_t db_proxy_group_update(long tenant_id, long id, const char *name, const char *description,
                                  const long *status, const long *sort,
                                  bool has_transport, const char *transport_config_json,
                                  const char *update_by);

// 删除分组（硬删 + 删关联）。调用方应已持分组写锁
db_result_t db_proxy_group_delete(long tenant_id, long id);

// ========== 代理-分组关联 ==========

// 取单代理的分组 id 列表，返回 JSON 数组（如 [1,2]）；调用方 free
char *db_proxy_group_ids_json(long tenant_id, long proxy_id);

// 批量取多个代理的分组：{ "proxyId": [gid,...], ... }。proxy_ids 程序数据直接拼。调用方 free
char *db_proxy_groups_batch_json(long tenant_id, const long *proxy_ids, int count);

// 设置单代理的分组（delete + insert）。校验代理存在 + 目标分组存在。调用方应已持分组写锁
db_result_t db_proxy_set_groups(long tenant_id, long proxy_id, const long *group_ids, int count);

// ========== 传输层配置（biz_proxy_config config_key='transport'）==========

// 取本租户传输配置 config_json（无则返回 "{}"）；调用方 free
char *db_proxy_transport_config_json(long tenant_id);

// 写本租户传输配置（upsert tenant_id + config_key='transport'，config_json 传 JSON 串）
db_result_t db_proxy_transport_config_update(long tenant_id, const char *config_json);

// 健康检查配置（biz_proxy_config config_key='health_check'）的读写由 db_proxy_health 模块负责
// （register_proxy_health_routes 认领健康端点）；init 通过 db_proxy_health_get_cron_enabled 取值

// ========== init 页面初始化数据 ==========

// { proxies:{rows,total}, groups:{rows}, proxyGroups:{pid:[gid]}, healthCheckConfig, transportConfig }
// 对齐 NestJS getInitData；调用方 free
char *db_proxy_init_json(long tenant_id);

// ========== Redis 路由态全量重建（写路径落库后调用）==========

// 读全部代理/分组/关联，HSET 到 qadmin:proxy:configs/groups + 重建 group:members:{gid}
// + 删除 DB 中已不存在的 stale field/member + INCR route:version + PUBLISH config-changed
void db_proxy_sync_redis(void);

#endif
