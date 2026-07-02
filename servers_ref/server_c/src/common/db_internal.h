// db.c 内部原语，暴露给 db_rbac.c（RBAC CRUD 拆分文件）共用同一连接 + 同一把锁
// 调用约定：db_lock() 后用 db_conn() 执行查询，完成后 db_unlock()
#ifndef QADMIN_DB_INTERNAL_H
#define QADMIN_DB_INTERNAL_H

#include <mysql/mysql.h>

void db_lock(void);
void db_unlock(void);
MYSQL *db_conn(void);

// 转义用户输入到 out（out 至少 2*strlen(in)+1）。调用方须持锁（db_lock）
void db_escape(char *out, const char *in);

// 堆缓冲转义：返回 malloc 的转义结果（调用方 free），杜绝定长栈缓冲溢出。
// in 为 NULL 按空串处理，OOM 返回 NULL。调用方须持锁（db_lock）
char *db_escape_dup(const char *in);

#endif
