#ifndef QADMIN_FRONTEND_NATIVE_H
#define QADMIN_FRONTEND_NATIVE_H
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
 const char *mysql_host,*mysql_user,*mysql_password,*mysql_database;
 int mysql_port;
 const char *redis_host,*redis_password; int redis_port,redis_db;
 const char *ch_url,*ch_user,*ch_password,*ch_database;
 const char *mysql_plugin_dir;
} fo_config;
/* Native C engine, linked in-process by both servers. No child processes or remote backend delegation. */
void fo_initialize(const fo_config *config);
char *fo_request(const char *method,const char *operation,const char *query_json,const char *body,const char *origin,const char *own_origin,const char *ip,int *status);
void fo_release(char *response);
void fo_maintain(void);
void fo_start(void);
void fo_stop(void);
#ifdef __cplusplus
}
#endif
#endif
