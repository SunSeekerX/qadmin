// 文件存储配置 + 文件记录 DB 层声明（db_file.c 落地）
// 逐字对齐 NestJS infra/file.service.ts：file_config（存储配置，master 唯一）+ file（文件记录）
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义防注入
// server_c 仅实现 local 存储后端（落盘），s3/ftp/sftp 记 knownGap
#ifndef QADMIN_DB_FILE_H
#define QADMIN_DB_FILE_H

#include "common/db_rbac.h"  // db_result_t

// 主存储配置（getMasterConfig 用）。config 为存储参数 JSON 原文（含真实凭据，不打码）
typedef struct {
  long id;
  char storage[16];   // local/s3/ftp/sftp
  char *config_json;  // malloc，调用方 free（可空时为 NULL）
  bool found;
} file_master_config_t;

// 单条文件记录 + 其存储配置（getContent 用）
typedef struct {
  char name[256];
  char path[512];
  char type[128];
  char storage[16];
  char *config_json;  // malloc，调用方 free
  bool found;
  bool config_found;
} file_record_t;

// 取主配置（master='1'）。found=false 表示未配置；config_json 为 malloc（调用方 free）
file_master_config_t db_file_master_config(void);

// 插入文件记录，返回新增 id（失败 ok=false）。create_time/update_time 取 UTC now
db_result_t db_file_insert_record(long config_id, const char *name, const char *path,
                                  const char *url, const char *type, long size);

// 取文件记录 + 其存储配置（按 id）。name/path/type/storage/config_json 写入 out
file_record_t db_file_get_record(long id);

// 文件分页：name(Like) 过滤，id DESC。返回 { rows, total } data JSON，调用方 free
char *db_file_list_json(const char *name, int page_num, int page_size);

// 删除文件记录（按 id 列表，WHERE id IN）。本端仅 local 存储：删 DB 记录前由调用方删盘文件
// 返回涉及的 {id, path, config_id} 供调用方删盘（写入 out，最多 max，返回数量）
typedef struct { long id; long config_id; char path[512]; char storage[16]; char *config_json; } file_del_item_t;
int db_file_load_del_items(const long *ids, int count, file_del_item_t *out, int max);
// 删 DB 记录（WHERE id IN）
void db_file_delete_records(const long *ids, int count);

// ===== 存储配置 CRUD =====

// 新增配置（master 默认 '0'）。config_json 为存储参数 JSON 原文
db_result_t db_file_config_add(const char *name, const char *storage, const char *config_json,
                               const char *master, const char *user_name);

// 取配置的 config JSON 原文（更新合并密钥用）。found=false 表示不存在；返回 malloc（调用方 free）
char *db_file_config_get_config_json(long id, bool *found);

// 更新配置（config_json 为已合并密钥后的原文）。配置不存在 ok=false
db_result_t db_file_config_update(long id, const char *name, const char *storage,
                                  const char *config_json, const char *master, const char *user_name);

// 设为主配置：先把所有 master='1' 降级，再把目标升主。配置不存在 ok=false
db_result_t db_file_config_set_master(long id, const char *user_name);

// 删除配置（按 id 列表）
void db_file_config_delete(const long *ids, int count);

// 配置分页：name(Like) 过滤，create_time ASC。出参 config 内密钥子键打码。返回 { rows, total }，调用方 free
char *db_file_config_list_json(const char *name, int page_num, int page_size);

#endif
