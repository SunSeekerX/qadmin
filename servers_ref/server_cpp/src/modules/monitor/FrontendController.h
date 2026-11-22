#pragma once
#include <drogon/HttpController.h>
#include <drogon/RequestStream.h>
class FrontendController : public drogon::HttpController<FrontendController> {
public:
 METHOD_LIST_BEGIN
 ADD_METHOD_TO(FrontendController::ingest,"/api-cpp/monitor/frontend/events",drogon::Post,drogon::Options);
 ADD_METHOD_TO(FrontendController::query,"/api-cpp/monitor/frontend/events",drogon::Get,"JwtAuthFilter");
 ADD_METHOD_TO(FrontendController::query,"/api-cpp/monitor/frontend/summary",drogon::Get,"JwtAuthFilter");
 ADD_METHOD_TO(FrontendController::query,"/api-cpp/monitor/frontend/alerts",drogon::Get,"JwtAuthFilter");
 ADD_METHOD_TO(FrontendController::query,"/api-cpp/monitor/frontend/config",drogon::Get,drogon::Put,"JwtAuthFilter");
 METHOD_LIST_END
 void ingest(const drogon::HttpRequestPtr&,drogon::RequestStreamPtr&&,std::function<void(const drogon::HttpResponsePtr&)>&&);
 void query(const drogon::HttpRequestPtr&,std::function<void(const drogon::HttpResponsePtr&)>&&);
};
void frontendMonitorStart();
void frontendMonitorStop();
void frontendMonitorInstallCors();
