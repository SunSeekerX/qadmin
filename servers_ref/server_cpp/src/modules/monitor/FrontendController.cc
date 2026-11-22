#include "FrontendController.h"
#include "frontend_native.h"
#include "common/Env.h"
#include "common/Authz.h"
#include "common/DbUtil.h"
#include "common/Common.h"
#include <json/json.h>
#include <iostream>

static drogon::HttpResponsePtr runFrontend(const drogon::HttpRequestPtr&req,const std::string&operation,const std::string*streamBody=nullptr){
 const std::string_view content=streamBody?std::string_view(*streamBody):req->body();
 if(content.size()>(operation=="config"?262144:65536)){auto r=drogon::HttpResponse::newHttpResponse();r->setStatusCode(drogon::k413RequestEntityTooLarge);return r;}
 if(req->method()==drogon::Post&&(req->getHeader("content-type").find("application/json")!=0 || (req->getHeader("content-type").size()>16 && req->getHeader("content-type")[16]!=';'))){auto r=drogon::HttpResponse::newHttpResponse();r->setStatusCode(drogon::k415UnsupportedMediaType);return r;}
 Json::Value query(Json::objectValue);for(const auto&item:req->getParameters())query[item.first]=item.second;
 if(content.find('\0')!=std::string_view::npos){auto r=drogon::HttpResponse::newHttpResponse();r->setStatusCode(drogon::k400BadRequest);return r;}
 Json::StreamWriterBuilder builder;builder["indentation"]="";std::string q=Json::writeString(builder,query),body(content);std::string origin=req->getHeader("origin"),own=(req->getHeader("x-forwarded-proto")=="https"?"https://":"http://")+req->getHeader("host");
 int status=200;char*json=fo_request(req->methodString(),operation.c_str(),q.c_str(),body.c_str(),origin.c_str(),own.c_str(),req->peerAddr().toIp().c_str(),&status);
 auto response=drogon::HttpResponse::newHttpResponse();response->setStatusCode(static_cast<drogon::HttpStatusCode>(status));response->setContentTypeCode(drogon::CT_APPLICATION_JSON);response->setBody(json?json:"{}");fo_release(json);
 if(operation=="events"&&(req->method()==drogon::Post||req->method()==drogon::Options)&&status<400){response->addHeader("Access-Control-Allow-Origin",origin);response->addHeader("Vary","Origin");response->addHeader("Access-Control-Allow-Methods","POST, OPTIONS");response->addHeader("Access-Control-Allow-Headers","Content-Type");response->addHeader("Access-Control-Max-Age","600");}
 return response;
}
void FrontendController::ingest(const drogon::HttpRequestPtr&req,drogon::RequestStreamPtr&&stream,std::function<void(const drogon::HttpResponsePtr&)>&&callback){
 if(req->method()==drogon::Options||!stream){callback(runFrontend(req,"events"));return;}
 auto body=std::make_shared<std::string>();auto responded=std::make_shared<bool>(false);auto cb=std::make_shared<std::function<void(const drogon::HttpResponsePtr&)>>(std::move(callback));
 stream->setStreamReader(drogon::RequestStreamReader::newReader([body,responded,cb](const char*data,size_t n){if(*responded)return;if(body->size()+n>65536){*responded=true;auto reply=drogon::HttpResponse::newHttpResponse();reply->setStatusCode(drogon::k413RequestEntityTooLarge);reply->setCloseConnection(true);(*cb)(reply);body->clear();return;}body->append(data,n);},[req,body,responded,cb](std::exception_ptr error){if(*responded)return;*responded=true;if(error){auto reply=drogon::HttpResponse::newHttpResponse();reply->setStatusCode(drogon::k400BadRequest);(*cb)(reply);return;}(*cb)(runFrontend(req,"events",body.get()));}));
}
void FrontendController::query(const drogon::HttpRequestPtr&req,std::function<void(const drogon::HttpResponsePtr&)>&&callback){const auto operation=req->path().substr(req->path().find_last_of('/')+1);try{if(DbUtil::currentTenantId(req)!=0)throw ApiException("platform administrator required",403);Authz::checkPermission(req,req->method()==drogon::Put?"monitor:frontend:edit":"monitor:frontend:list","zh-CN");callback(runFrontend(req,operation));}catch(const ApiException&e){callback(Common::fail(e));}catch(const std::exception&e){std::cerr<<"[FrontendObservability] "<<e.what()<<'\n';callback(Common::fail(ApiException("frontend telemetry unavailable",503)));}}
void frontendMonitorStart(){const auto&e=Env::get();fo_config c={e.dbHost.c_str(),e.dbUser.c_str(),e.dbPassword.c_str(),e.dbDatabase.c_str(),e.dbPort,e.redisHost.c_str(),e.redisPassword.c_str(),e.redisPort,e.redisDb,e.clickhouseUrl.c_str(),e.clickhouseUser.c_str(),e.clickhousePassword.c_str(),e.clickhouseDatabase.c_str()};c.mysql_plugin_dir=e.mysqlPluginDir.c_str();fo_initialize(&c);fo_start();}
void frontendMonitorStop(){fo_stop();}
void frontendMonitorInstallCors(){drogon::app().registerPreRoutingAdvice([](const drogon::HttpRequestPtr&req){if(req->path()=="/api-cpp/monitor/frontend/events"&&req->method()==drogon::Options)req->attributes()->insert("drogon.customCORShandling",true);});}
