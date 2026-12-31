#include "modules/login/LoginController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "modules/login/AuthService.h"
#include "modules/login/CaptchaService.h"

using namespace drogon;

namespace {
AuthService authService;
CaptchaService captchaService;
}  // namespace

void LoginController::captchaImage(const HttpRequestPtr& req,
                                   std::function<void(const HttpResponsePtr&)>&& callback) {
  // 对齐 NestJS：仅当该 IP 失败达阈值才下发；否则 { captchaEnabled:false }
  std::string scene = req->getParameter("scene");
  std::string ip = Common::reqIp(req);
  bool need = scene == "register" || authService.checkCaptchaRequired(ip);
  Json::Value data(Json::objectValue);
  if (!need) {
    data["captchaEnabled"] = false;
    callback(Common::ok(data));
    return;
  }
  Json::Value cap = captchaService.create();
  data["captchaEnabled"] = true;
  data["img"] = cap["img"];
  data["uuid"] = cap["uuid"];
  callback(Common::ok(data));
}

void LoginController::checkCaptchaRequired(const HttpRequestPtr& req,
                                           std::function<void(const HttpResponsePtr&)>&& callback) {
  Json::Value data(Json::objectValue);
  data["captchaRequired"] = authService.checkCaptchaRequired(Common::reqIp(req));
  callback(Common::ok(data));
}

void LoginController::login(const HttpRequestPtr& req,
                            std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    std::string username = (*body).get("username", "").asString();
    std::string password = (*body).get("password", "").asString();
    std::string uuid = (*body).get("uuid", "").asString();
    std::string code = (*body).get("code", "").asString();

    UserRow user = authService.validateLogin(req, username, password, uuid, code, lang);
    Json::Value result = authService.issueToken(req, user);
    callback(Common::ok(result));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[login] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void LoginController::logout(const HttpRequestPtr& req,
                             std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string auth = req->getHeader("authorization");
  if (auth.size() >= 7 && auth.compare(0, 7, "Bearer ") == 0) {
    try {
      authService.logout(auth.substr(7));
    } catch (const std::exception& e) {
      std::cerr << "[logout] " << e.what() << '\n';
    }
  }
  callback(Common::ok());
}

void LoginController::sessionHeartbeat(const HttpRequestPtr& req,
                                       std::function<void(const HttpResponsePtr&)>&& callback) {
  Json::Value data(Json::objectValue);
  data["idleExpireAt"] = Json::Int64(req->attributes()->get<long>("idleExpireAt")) * 1000;
  data["maxExpireAt"] = Json::Int64(req->attributes()->get<long>("maxExpireAt")) * 1000;
  callback(Common::ok(data));
}

void LoginController::getInfo(const HttpRequestPtr& req,
                              std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    long userId = req->attributes()->get<long>("userId");
    callback(Common::ok(authService.getInfo(userId)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[getInfo] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void LoginController::getRouters(const HttpRequestPtr& req,
                                 std::function<void(const HttpResponsePtr&)>&& callback) {
  try {
    long userId = req->attributes()->get<long>("userId");
    callback(Common::ok(authService.getRouters(userId)));
  } catch (const std::exception& e) {
    std::cerr << "[getRouters] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
