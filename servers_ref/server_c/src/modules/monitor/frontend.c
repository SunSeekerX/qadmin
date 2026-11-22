#include "handlers.h"
#include "common/authz.h"
#include "common/env.h"
#include "common/http.h"
#include "frontend_native.h"
#include <cjson/cJSON.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

static enum MHD_Result send_response(struct MHD_Connection*conn,int status,char*body,const char*origin){struct MHD_Response*r=MHD_create_response_from_buffer(body?strlen(body):0,body?body:"",MHD_RESPMEM_MUST_COPY);MHD_add_response_header(r,"Content-Type","application/json; charset=utf-8");if(origin&&*origin&&status<400){MHD_add_response_header(r,"Access-Control-Allow-Origin",origin);MHD_add_response_header(r,"Vary","Origin");MHD_add_response_header(r,"Access-Control-Allow-Methods","POST, OPTIONS");MHD_add_response_header(r,"Access-Control-Allow-Headers","Content-Type");MHD_add_response_header(r,"Access-Control-Max-Age","600");}enum MHD_Result result=MHD_queue_response(conn,status,r);MHD_destroy_response(r);fo_release(body);return result;}
enum MHD_Result register_frontend_routes(struct MHD_Connection*conn,http_ctx_t*ctx,bool*matched){
 const char*base="/monitor/frontend/";*matched=strncmp(ctx->path,base,strlen(base))==0;if(!*matched)return MHD_NO;if(ctx->body&&strlen(ctx->body)!=ctx->body_len)return http_send_error_status(conn,400,400,"invalid raw JSON NUL");const char*operation=ctx->path+strlen(base);int public_ingest=!strcmp(operation,"events")&&(!strcmp(ctx->method,"POST")||!strcmp(ctx->method,"OPTIONS"));
 if(!public_ingest){const char*err=auth_guard(ctx);if(err)return http_send_biz_error(conn,ctx->accept_language,err);if(ctx->auth_tenant_id!=0)return http_send_error_status(conn,403,403,"platform administrator required");const char*perm=!strcmp(ctx->method,"PUT")?"monitor:frontend:edit":"monitor:frontend:list";err=authz_require(ctx,&perm,1,AUTHZ_OR);if(err)return http_send_biz_error(conn,ctx->accept_language,err);}
 if(!strcmp(ctx->method,"POST")){const char*type=MHD_lookup_connection_value(conn,MHD_HEADER_KIND,"Content-Type");if(!type||strncmp(type,"application/json",16)||(type[16]&&type[16]!=';'))return http_send_error_status(conn,415,415,"JSON required");}
 cJSON*q=cJSON_CreateObject();const char*names[]={"project","app","environment","route","action","metric","release","device","browser","pageSize","hours","page","limit","sort","order","sampleClass","state"};for(size_t i=0;i<sizeof(names)/sizeof(*names);i++){const char*v=MHD_lookup_connection_value(conn,MHD_GET_ARGUMENT_KIND,names[i]);if(v)cJSON_AddStringToObject(q,names[i],v);}char*query=cJSON_PrintUnformatted(q);cJSON_Delete(q);const char*origin=MHD_lookup_connection_value(conn,MHD_HEADER_KIND,"Origin"),*host=MHD_lookup_connection_value(conn,MHD_HEADER_KIND,"Host"),*proto=MHD_lookup_connection_value(conn,MHD_HEADER_KIND,"X-Forwarded-Proto");char own[512];snprintf(own,sizeof(own),"%s://%s",proto&&!strcmp(proto,"https")?"https":"http",host?host:"");int status=200;char*body=fo_request(ctx->method,operation,query,ctx->body,origin,own,ctx->client_ip,&status);free(query);return send_response(conn,status,body,public_ingest?origin:NULL);
}
void frontend_monitor_start(void){fo_config c={g_env.db_host,g_env.db_user,g_env.db_password,g_env.db_database,g_env.db_port,g_env.redis_host,g_env.redis_password,g_env.redis_port,g_env.redis_db,g_env.clickhouse_url,g_env.clickhouse_user,g_env.clickhouse_password,g_env.clickhouse_database};c.mysql_plugin_dir=g_env.mysql_plugin_dir;fo_initialize(&c);fo_start();}
