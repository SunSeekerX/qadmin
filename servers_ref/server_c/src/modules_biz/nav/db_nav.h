// 导航管理 CRUD 查询声明（db_nav.c 落地）。逐字对齐 NestJS NavService
// biz_nav_category / biz_nav_website 为全局表，无租户隔离（无 tenant_id 列）
// 与 db.c 共用同一 MySQL 连接 + 锁（db_internal.h）；用户输入一律 db_escape 转义
// 注意：biz_nav_website 的分类外键列名是 camelCase 的 `categoryId`（DB 实际列名），SQL 须照写
#ifndef QADMIN_DB_NAV_H
#define QADMIN_DB_NAV_H

#include <stdbool.h>
#include "common/db_rbac.h"  // db_result_t

// ========== 分类 biz_nav_category ==========

// 分类分页：order sort ASC, create_time ASC。返回 { rows, total } data JSON；调用方 free
char *db_nav_category_list_json(int page_num, int page_size);

// 单分类（按 id），返回 data JSON（不存在返回 "null"）；调用方 free
char *db_nav_category_one_json(long id);

// 新增分类（sort 缺省 0）。返回 db_result_t，affected 为新增主键
db_result_t db_nav_category_create(const char *name, const long *sort, const char *remark, const char *cu_by);

// 编辑分类（仅更新非 NULL 字段；恒更新 update_time/update_by）。id 不存在时 ok=false
db_result_t db_nav_category_update(long id, const char *name, const long *sort, const char *remark, const char *by);

// 删除单分类 + 其下网站；不存在时 ok=false
db_result_t db_nav_category_delete(long id);

// 批量删除分类 + 其下网站（IN(...) 一条 SQL）
db_result_t db_nav_category_delete_many(const long *ids, int count);

// ========== 网站 biz_nav_website ==========

// 全部网站（order sort ASC），返回 data JSON 数组；调用方 free
char *db_nav_website_list_all_json(void);

// 单网站（按 id），返回 data JSON（不存在返回 "null"）；调用方 free
char *db_nav_website_one_json(long id);

// 某分类下网站（order sort ASC），返回 data JSON 数组；调用方 free
char *db_nav_website_by_category_json(long category_id);

// 某分类下网站分页：order sort ASC, create_time ASC。返回 { rows, total } data JSON；调用方 free
char *db_nav_website_by_category_paging_json(long category_id, int page_num, int page_size);

// 新增网站（先校验分类存在；sort 缺省 0）。category_not_found 写回（true 时分类不存在）
db_result_t db_nav_website_create(const char *name, const char *description, const char *url,
                                  const char *color, const long *sort, long category_id,
                                  const char *remark, const char *cu_by, bool *category_not_found);

// 编辑网站（仅更新非 NULL 字段；提供 category_id 时校验分类存在）。category_not_found 写回
db_result_t db_nav_website_update(long id, const char *name, const char *description, const char *url,
                                  const char *color, const long *sort, const long *category_id,
                                  const char *remark, const char *by, bool *category_not_found);

// 删除单网站；不存在时 ok=false
db_result_t db_nav_website_delete(long id);

// 批量删除网站（IN(...) 一条 SQL）
db_result_t db_nav_website_delete_many(const long *ids, int count);

// ========== 通用 ==========

// 更新排序：type=0 分类 / 1 网站。恒更新 update_time
db_result_t db_nav_update_sort(int is_website, long id, long sort);

// 前端展示数据：[{id,name,sort,items:[{id,name,description,url,color,sort}]}]（分类 sort 升序，items sort 升序）
// 调用方 free
char *db_nav_full_data_json(void);

#endif
