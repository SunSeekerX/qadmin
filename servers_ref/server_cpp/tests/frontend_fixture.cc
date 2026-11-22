#include <drogon/drogon.h>
#include "modules/monitor/FrontendController.h"
#include "modules/monitor/frontend_native.h"
#include "common/Env.h"
#include "common/Common.h"
#include "common/Authz.h"
#include <cstdlib>
#include <string>
#include <iostream>
class JwtAuthFilter:public drogon::HttpFilter<JwtAuthFilter>{public:void doFilter(const drogon::HttpRequestPtr&req,drogon::FilterCallback&&fail,drogon::FilterChainCallback&&next)override{const auto&token=req->getHeader("authorization");long uid=0;int tenant=0;if(token=="Bearer fixture-admin")uid=42;else if(token=="Bearer fixture-read")uid=43;else if(token=="Bearer fixture-none")uid=44;else if(token=="Bearer fixture-tenant"){uid=45;tenant=9;}if(!uid){fail(Common::fail(ApiException("fixture identity missing",401)));return;}req->attributes()->insert("userId",uid);req->attributes()->insert("tenantId",tenant);next();}};
int main(){const auto&e=Env::get();if(e.dbHost!="127.0.0.1"||e.dbDatabase.rfind("frontend_fixture_",0)!=0){std::cerr<<"task-owned stores required\n";return 2;}drogon::app().createRedisClient(e.redisHost,(unsigned short)e.redisPort,"default",e.redisPassword,2,false,5,e.redisDb);fo_config c={e.dbHost.c_str(),e.dbUser.c_str(),e.dbPassword.c_str(),e.dbDatabase.c_str(),e.dbPort,e.redisHost.c_str(),e.redisPassword.c_str(),e.redisPort,e.redisDb,e.clickhouseUrl.c_str(),e.clickhouseUser.c_str(),e.clickhousePassword.c_str(),e.clickhouseDatabase.c_str()};c.mysql_plugin_dir=e.mysqlPluginDir.c_str();fo_initialize(&c);fo_start();int port=std::atoi(std::getenv("FRONTEND_FIXTURE_PORT"));drogon::app().addListener("127.0.0.1",(uint16_t)port);drogon::app().setThreadNum(4);drogon::app().enableRequestStream();frontendMonitorInstallCors();drogon::app().setLogLevel(trantor::Logger::kWarn);drogon::app().registerHandler("/fixture/maintain",[](const drogon::HttpRequestPtr&req,std::function<void(const drogon::HttpResponsePtr&)>&&cb){if(req->getHeader("authorization")!="Bearer fixture-admin"){cb(Common::fail(ApiException("denied",403)));return;}fo_maintain();cb(Common::ok());},{drogon::Post});std::cout<<"frontend C++ fixture "<<port<<std::endl;drogon::app().run();return 0;}
