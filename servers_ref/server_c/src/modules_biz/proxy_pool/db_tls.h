// TLS 指纹配置 biz_tls_fingerprint_profile CRUD（db_tls.c 落地）
// 列名/逻辑逐字对齐 NestJS tls_fingerprint.service.ts；与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）
// 硬删除；自有配置隔离，tenant 0 内置配置共享只读；用户输入一律 db_escape 转义防注入
//
// 写路径（create/update/delete）落库后由 handler 广播变更：
//   INCR qadmin:tls_fp:version + PUBLISH qadmin:tls_fp:changed（跨后端 reload 契约）
#ifndef QADMIN_DB_TLS_H
#define QADMIN_DB_TLS_H

#include <stdbool.h>
#include "common/db_rbac.h"  // db_result_t

// 配置列表 order by sort ASC, id ASC。返回 { rows } 形态 data JSON；调用方 free
char *db_tls_list_json(long tenant_id);

// 单配置详情（findById），返回 data JSON（不存在返回 "null"）；调用方 free
char *db_tls_one_json(long tenant_id, long id);

// 新增配置：name 必填；description/ciphers/ecdh_curve/sigalgs/min_version/max_version 可空（NULL=NULL 列）；
// alpn_json 为 ALPN 协议 JSON 数组串（NULL=NULL 列）。is_builtin=0 status=1 sort=0（对齐 NestJS create）。
// out.affected=新增主键
db_result_t db_tls_create(long tenant_id, const char *name, const char *description, const char *ciphers,
                          const char *ecdh_curve, const char *sigalgs, const char *alpn_json,
                          const char *min_version, const char *max_version, const char *cu_by);

// 编辑配置：has_* 标记字段是否参与更新；字符串字段 has 且值为""表清空(NULL)、非空表设值。
// status/sort 传 NULL 表不更新。alpn_json：has_alpn 且非 NULL 表设值，has_alpn 且 NULL 表清空
db_result_t db_tls_update(long tenant_id, long id, bool has_name, const char *name,
                          bool has_desc, const char *description,
                          bool has_ciphers, const char *ciphers,
                          bool has_ecdh, const char *ecdh_curve,
                          bool has_sigalgs, const char *sigalgs,
                          bool has_alpn, const char *alpn_json,
                          bool has_min, const char *min_version,
                          bool has_max, const char *max_version,
                          const long *status, const long *sort, const char *update_by);

// 删除配置（硬删）。不存在时 out.err="配置不存在"（对齐 NestJS remove）
db_result_t db_tls_delete(long tenant_id, long id);

#endif
