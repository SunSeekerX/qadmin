#include "modules/system/SmsController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules/system/SmsService.h"

using namespace drogon;

namespace {
SmsService smsService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[sms] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}
}  // namespace

// ========== 渠道 ==========

void SmsController::channelList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sms-channel:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(
        smsService.channelList(req->getParameter("signature"), req->getParameter("status"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sms.channelList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SmsController::channelEnabledList(const HttpRequestPtr& req,
                                       std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    callback(Common::ok(smsService.channelEnabledList()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sms.channelEnabledList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SmsController::addChannel(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sms-channel:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "code", lang);
    smsService.addChannel(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sms.addChannel] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SmsController::updateChannel(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sms-channel:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    smsService.updateChannel(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sms.updateChannel] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SmsController::deleteChannel(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                  std::string ids) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sms-channel:remove", lang);
    smsService.deleteChannel(DbUtil::parseIdList(ids));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sms.deleteChannel] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SmsController::channelOne(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                               std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sms-channel:query", lang);
    callback(Common::ok(smsService.findChannelById(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sms.channelOne] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== 模板 ==========

void SmsController::templateList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sms-template:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(smsService.templateList(req->getParameter("code"), req->getParameter("status"), page.skip,
                                                page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sms.templateList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SmsController::addTemplate(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sms-template:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "code", lang);
    Validate::reqString(*body, "content", lang);
    Validate::reqNumber(*body, "channelId", lang);
    smsService.addTemplate(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sms.addTemplate] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SmsController::updateTemplate(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sms-template:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    smsService.updateTemplate(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sms.updateTemplate] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SmsController::deleteTemplate(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                   std::string ids) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sms-template:remove", lang);
    smsService.deleteTemplate(DbUtil::parseIdList(ids));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sms.deleteTemplate] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SmsController::templateOne(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sms-template:query", lang);
    callback(Common::ok(smsService.findTemplateById(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sms.templateOne] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== 日志 / 发送 ==========

void SmsController::logList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sms-log:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(
        smsService.logList(req->getParameter("mobile"), req->getParameter("sendStatus"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sms.logList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void SmsController::sendTest(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:sms-template:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    std::string mobile = (*body).get("mobile", "").asString();
    std::string templateCode = (*body).get("templateCode", "").asString();
    Json::Value params = body->isMember("params") ? (*body)["params"] : Json::Value(Json::objectValue);
    callback(Common::ok(smsService.sendSms(mobile, templateCode, params)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[sms.sendTest] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
