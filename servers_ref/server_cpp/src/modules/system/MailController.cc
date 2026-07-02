#include "modules/system/MailController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules/system/MailService.h"

using namespace drogon;

namespace {
MailService mailService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[mail] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}
}  // namespace

// ========== 账号 ==========

void MailController::accountList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:mail-account:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(
        mailService.accountList(req->getParameter("mail"), req->getParameter("status"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[mail.accountList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MailController::accountEnabledList(const HttpRequestPtr& req,
                                        std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    callback(Common::ok(mailService.accountEnabledList()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[mail.accountEnabledList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MailController::addAccount(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:mail-account:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "mail", lang);
    Validate::reqString(*body, "host", lang);
    Validate::reqNumber(*body, "port", lang);
    mailService.addAccount(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[mail.addAccount] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MailController::updateAccount(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:mail-account:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    mailService.updateAccount(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[mail.updateAccount] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MailController::deleteAccount(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                   std::string ids) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:mail-account:remove", lang);
    mailService.deleteAccount(DbUtil::parseIdList(ids));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[mail.deleteAccount] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MailController::accountOne(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:mail-account:query", lang);
    callback(Common::ok(mailService.findAccountById(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[mail.accountOne] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== 模板 ==========

void MailController::templateList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:mail-template:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(mailService.templateList(req->getParameter("code"), req->getParameter("status"), page.skip,
                                                 page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[mail.templateList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MailController::addTemplate(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:mail-template:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "code", lang);
    Validate::reqString(*body, "title", lang);
    Validate::reqString(*body, "content", lang);
    Validate::reqNumber(*body, "accountId", lang);
    mailService.addTemplate(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[mail.addTemplate] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MailController::updateTemplate(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:mail-template:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    mailService.updateTemplate(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[mail.updateTemplate] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MailController::deleteTemplate(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                    std::string ids) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:mail-template:remove", lang);
    mailService.deleteTemplate(DbUtil::parseIdList(ids));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[mail.deleteTemplate] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MailController::templateOne(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                                 std::string id) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:mail-template:query", lang);
    callback(Common::ok(mailService.findTemplateById(pathId(id, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[mail.templateOne] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// ========== 日志 / 发送 ==========

void MailController::logList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:mail-log:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(
        mailService.logList(req->getParameter("toMail"), req->getParameter("sendStatus"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[mail.logList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MailController::sendTest(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:mail-template:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    std::string to = (*body).get("to", "").asString();
    std::string templateCode = (*body).get("templateCode", "").asString();
    Json::Value params = body->isMember("params") ? (*body)["params"] : Json::Value(Json::objectValue);
    callback(Common::ok(mailService.send(to, templateCode, params)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[mail.sendTest] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
