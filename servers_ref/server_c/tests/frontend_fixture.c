/* Isolated fixture replaces JWT identity only; actual C platform/role/permission route checks remain. */
#include "handlers.h"
#include "common/env.h"
#include "common/redis.h"
#include "common/log.h"
#include "modules/monitor/frontend_native.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
env_t g_env;
void qlog(log_level_t level,const char*module,const char*format,...){(void)level;fprintf(stderr,"[%s] ",module);va_list ap;va_start(ap,format);vfprintf(stderr,format,ap);va_end(ap);fputc('\n',stderr);}
static const char*value(const char*name,const char*def){const char*v=getenv(name);return v?v:def;}
const char*auth_guard(http_ctx_t*c){if(!strcmp(c->authorization?c->authorization:"","Bearer fixture-admin"))c->auth_user_id=42;else if(!strcmp(c->authorization?c->authorization:"","Bearer fixture-read"))c->auth_user_id=43;else if(!strcmp(c->authorization?c->authorization:"","Bearer fixture-none"))c->auth_user_id=44;else if(!strcmp(c->authorization?c->authorization:"","Bearer fixture-tenant")){c->auth_user_id=45;c->auth_tenant_id=9;}else return "SESSION_EXPIRED";return NULL;}
typedef struct{char body[262145];size_t used;int oversized;} request;
static enum MHD_Result respond(void*cls,struct MHD_Connection*conn,const char*url,const char*method,const char*version,const char*upload,size_t*size,void**owned){(void)cls;(void)version;if(!*owned){*owned=calloc(1,sizeof(request));const char*length=MHD_lookup_connection_value(conn,MHD_HEADER_KIND,"Content-Length");if(length&&strtoull(length,NULL,10)>(strstr(url,"/frontend/config")?262144:65536))return http_send_error_status(conn,413,413,"too large");return MHD_YES;}request*r=*owned;if(*size){if(r->oversized||r->used+*size>(strstr(url,"/frontend/config")?262144:65536)){r->oversized=1;*size=0;MHD_set_connection_option(conn,MHD_CONNECTION_OPTION_TIMEOUT,(unsigned int)5);return MHD_YES;}memcpy(r->body+r->used,upload,*size);r->used+=*size;*size=0;return MHD_YES;}if(r->oversized)return http_send_error_status(conn,413,413,"too large");http_ctx_t c={0};c.method=method;c.path=url;if(!strncmp(url,"/api-c/",7))c.path=url+6;c.body=r->body;c.body_len=r->used;c.authorization=MHD_lookup_connection_value(conn,MHD_HEADER_KIND,"Authorization");c.accept_language="zh-CN";c.client_ip="127.0.0.1";if(!strcmp(c.path,"/fixture/maintain")||!strcmp(c.path,"/fixture/frontend/maintain")){if(auth_guard(&c)||c.auth_user_id!=42)return http_send_error_status(conn,403,403,"denied");fo_maintain();return http_send_ok(conn,"zh-CN","{}");}bool matched=0;enum MHD_Result result=register_frontend_routes(conn,&c,&matched);return matched?result:http_send_error_status(conn,404,404,"not found");}
static void completed(void*cls,struct MHD_Connection*conn,void**owned,enum MHD_RequestTerminationCode reason){(void)cls;(void)conn;(void)reason;free(*owned);*owned=NULL;}
int main(void){g_env.db_host=value("DB_HOST","");g_env.db_port=atoi(value("DB_PORT","3306"));g_env.db_user=value("DB_USER","root");g_env.db_password=value("DB_PASSWORD","");g_env.db_database=value("DB_DATABASE","");if(strcmp(g_env.db_host,"127.0.0.1")||strncmp(g_env.db_database,"frontend_fixture_",17)){fprintf(stderr,"isolated fixture stores required\n");return 2;}g_env.redis_host=value("REDIS_HOST","127.0.0.1");g_env.redis_port=atoi(value("REDIS_PORT","6379"));g_env.redis_db=atoi(value("REDIS_DB","0"));g_env.redis_password=value("REDIS_PASSWORD","");g_env.clickhouse_url=value("CLICKHOUSE_URL","");g_env.clickhouse_user=value("CLICKHOUSE_USER","default");g_env.clickhouse_password=value("CLICKHOUSE_PASSWORD","");g_env.clickhouse_database=value("CLICKHOUSE_DATABASE","");g_env.i18n_enabled=0;g_env.i18n_default_lang="zh-CN";g_env.tenant_enable=1;redis_init();fo_config config={g_env.db_host,g_env.db_user,g_env.db_password,g_env.db_database,g_env.db_port,g_env.redis_host,g_env.redis_password,g_env.redis_port,g_env.redis_db,g_env.clickhouse_url,g_env.clickhouse_user,g_env.clickhouse_password,g_env.clickhouse_database};config.mysql_plugin_dir=value("MYSQL_PLUGIN_DIR","");fo_initialize(&config);fo_start();int port=atoi(value("FRONTEND_FIXTURE_PORT","10319"));struct MHD_Daemon*d=MHD_start_daemon(MHD_USE_INTERNAL_POLLING_THREAD,port,NULL,NULL,respond,NULL,MHD_OPTION_NOTIFY_COMPLETED,completed,NULL,MHD_OPTION_END);if(!d)return 3;printf("frontend C fixture listening %d\n",port);fflush(stdout);
#ifdef _WIN32
 Sleep(900000);
#else
 sleep(900);
#endif
 MHD_stop_daemon(d);return 0;}
