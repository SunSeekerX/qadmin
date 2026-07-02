// 代码生成元数据 DB 层声明（db_gen.c 落地）
// 逐字对齐 NestJS gen.service.ts 的 DB 部分：gen_table / gen_table_column CRUD + information_schema 自省
// 与 db.c 共用同一 MySQL 连接 + 同一把锁（db_internal.h）；用户输入一律 db_escape 转义
// gen 模块为平台级工具，无租户隔离、无 del_flag（硬删除）
#ifndef QADMIN_DB_GEN_H
#define QADMIN_DB_GEN_H

#include <stdbool.h>
#include "common/db_rbac.h"  // db_result_t

// gen_table 行（含挂载的列），供模板渲染。字符串字段定长拷贝，避免堆管理
typedef struct {
  long table_id;
  char table_name[256];
  char table_comment[512];
  char class_name[128];
  char tpl_category[64];
  char package_name[256];
  char module_name[64];
  char business_name[64];
  char function_name[128];
  char function_author[64];
  char gen_type[4];
  char gen_path[256];
  long parent_menu_id;  // <0 表示 NULL
  char tree_code[128];
  char tree_parent_code[128];
  char tree_name[128];
  char sub_table_name[128];
  char sub_table_fk_name[128];
  bool found;
} gen_table_t;

// gen_table_column 行
typedef struct {
  long column_id;
  long table_id;
  char column_name[256];
  char column_comment[512];
  char column_type[128];
  char java_type[64];
  char java_field[256];
  char is_pk[4];
  char is_increment[4];
  char is_required[4];
  char is_insert[4];
  char is_edit[4];
  char is_list[4];
  char is_query[4];
  char query_type[64];
  char html_type[64];
  char dict_type[256];
  long sort;
} gen_column_t;

// ===== 列表 / 查询（返回 JSON 串，调用方 free）=====

// 已导入生成表分页：tableName/tableComment(Like)。返回 { rows, total } data JSON
char *db_gen_list_json(const char *table_name, const char *table_comment, int page_num, int page_size);

// 数据库待导入表分页（读 information_schema，排除已导入 + gen_table 自身）。返回 { rows, total } data JSON
char *db_gen_db_list_json(const char *table_name, const char *table_comment, int page_num, int page_size);

// ===== 模板渲染用：装载表 + 列到结构体 =====

// 按 tableId 装载 gen_table 行（found=false 表示不存在）
gen_table_t db_gen_find_table_by_id(long table_id);

// 按 tableName 装载 gen_table 行
gen_table_t db_gen_find_table_by_name(const char *table_name);

// 装载某表的列（按 sort ASC）到 out（最多 max），返回数量
int db_gen_load_columns(long table_id, gen_column_t *out, int max);

// ===== 写操作 =====

// 导入表（逐表：查重 → 读 information_schema 表注释/列 → 建 gen_table + gen_table_column）
db_result_t db_gen_import_tables(const char *const *table_names, int count);

// 修改生成配置：tableId 校验存在；表行白名单 + 列逐条 UPDATE（仅 columnId>0）
// columns_json 为前端传来的 columns 数组（cJSON 字符串），NULL/空则只更新表行
db_result_t db_gen_update(const char *body_json);

// 删除生成配置（表 + 列，两条 IN 删除）
db_result_t db_gen_delete(const long *table_ids, int count);

// 同步数据库：新增列补入，删除列移除，已有列配置保留
db_result_t db_gen_synch_db(const char *table_name);

#endif
