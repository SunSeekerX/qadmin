#include "modules/system/MenuController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules/system/MenuService.h"

using namespace drogon;

namespace {
MenuService menuService;

// 路径参数 → long（非法抛 400）
long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[menu] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}
}  // namespace

void MenuController::add(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:menu:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "menuName", lang);
    Validate::reqNumber(*body, "orderNum", lang);
    Validate::reqString(*body, "menuType", lang);
    Validate::reqNumber(*body, "parentId", lang);
    menuService.addOrUpdate(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[menu.add] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MenuController::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:menu:query", lang);
    callback(Common::ok(menuService.list(req->getParameter("menuName"), req->getParameter("status"))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[menu.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MenuController::treeselect(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    // 被角色分配菜单/租户套餐选菜单调用，按这些场景权限放行（对齐 NestJS）
    Authz::checkPermission(req, {"system:menu:query", "system:role:query", "system:tenant:add", "system:tenant:edit"},
                           Authz::Logical::kOr, lang);
    callback(Common::ok(menuService.treeselect()));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[menu.treeselect] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MenuController::roleMenuTreeselect(const HttpRequestPtr& req,
                                        std::function<void(const HttpResponsePtr&)>&& callback, std::string roleId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, {"system:role:query", "system:menu:query"}, Authz::Logical::kOr, lang);
    Json::Value data(Json::objectValue);
    data["menus"] = menuService.treeselect();
    Json::Value keys(Json::arrayValue);
    for (long k : menuService.getCheckedKeys(pathId(roleId, lang))) keys.append(static_cast<Json::Int64>(k));
    data["checkedKeys"] = keys;
    callback(Common::ok(data));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[menu.roleMenuTreeselect] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MenuController::outList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                            std::string menuId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:menu:query", lang);
    callback(Common::ok(menuService.outList(pathId(menuId, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[menu.outList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MenuController::update(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:menu:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    menuService.addOrUpdate(*body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[menu.update] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MenuController::remove(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                           std::string menuId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:menu:remove", lang);
    long id = pathId(menuId, lang);
    if (menuService.hasChildren(id)) throw ApiException(I18n::t("common.fail", lang), 500);  // 存在子菜单
    menuService.remove(id);
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[menu.remove] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void MenuController::one(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                        std::string menuId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:menu:query", lang);
    callback(Common::ok(menuService.findRawById(pathId(menuId, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[menu.one] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
