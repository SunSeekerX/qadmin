#include "modules/system/RoleController.h"

#include <climits>

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules/common/ExcelHttp.h"
#include "modules/system/RoleService.h"
#include "modules/system/UserService.h"

using namespace drogon;

namespace {
RoleService roleService;
UserService userService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[role] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}

long queryLong(const HttpRequestPtr& req, const std::string& k) {
  std::string v = req->getParameter(k);
  if (v.empty()) return 0;
  try {
    return std::stol(v);
  } catch (...) {
    return 0;
  }
}

// 角色下用户列表（allocatedList/unallocatedList 共用，reverse=未分配）
void authUserList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback, bool reverse) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:role:query", lang);
    long roleId = queryLong(req, "roleId");
    auto page = DbUtil::page(req);
    callback(Common::ok(userService.list(req, req->getParameter("userName"), req->getParameter("phonenumber"), "", 0,
                                          "", roleId, reverse, page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[role.authUserList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
}  // namespace

void RoleController::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:role:query", lang);
    auto page = DbUtil::page(req);
    callback(Common::ok(roleService.list(req, req->getParameter("roleName"), req->getParameter("roleKey"),
                                         req->getParameter("status"), page.skip, page.take)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[role.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

// 导出角色列表 Excel（对齐 NestJS @Post('export')，status 字典 sys_normal_disable）
void RoleController::exportExcel(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:role:export", lang);
    Json::Value data = roleService.list(req, req->getParameter("roleName"), req->getParameter("roleKey"),
                                        req->getParameter("status"), 0, 0);
    std::vector<Excel::Column> cols = {
        {"roleId", "角色ID", "", "", {}, "", "", false},
        {"roleName", "角色名称", "", "", {}, "", "", false},
        {"roleKey", "角色权限字符串", "", "", {}, "", "", false},
        {"roleSort", "显示顺序", "", "", {}, "", "", false},
        {"status", "角色状态", "sys_normal_disable", "", {}, "", "", false},
    };
    callback(ExcelHttp::download(Excel::exportXlsx(cols, data["rows"], ExcelHttp::dictResolver()), "role.xlsx"));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[role.export] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void RoleController::dataScope(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:role:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    roleService.updateDataScope(req, *body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[role.dataScope] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void RoleController::changeStatus(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:role:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    roleService.changeStatus(req, (*body)["roleId"].asInt64(), (*body)["status"].asString(),
                             DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[role.changeStatus] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void RoleController::allocatedList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  authUserList(req, std::move(callback), false);
}

void RoleController::unallocatedList(const HttpRequestPtr& req,
                                     std::function<void(const HttpResponsePtr&)>&& callback) {
  authUserList(req, std::move(callback), true);
}

void RoleController::cancel(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:role:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    roleService.cancel(req, (*body)["roleId"].asInt64(), {(*body)["userId"].asInt64()});
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[role.cancel] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void RoleController::cancelAll(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:role:edit", lang);
    long roleId = queryLong(req, "roleId");
    roleService.cancel(req, roleId, DbUtil::parseIdList(req->getParameter("userIds")));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[role.cancelAll] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void RoleController::selectAll(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:role:edit", lang);
    long roleId = queryLong(req, "roleId");
    roleService.selectAll(req, roleId, DbUtil::parseIdList(req->getParameter("userIds")));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[role.selectAll] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void RoleController::add(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:role:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "roleName", lang);
    Validate::reqNonEmptyString(*body, "roleKey", lang);  // @IsNotEmpty：空串绕过唯一去重，入口挡掉
    Validate::reqNumber(*body, "roleSort", lang);
    Validate::reqBool(*body, "menuCheckStrictly", lang);
    Validate::reqBool(*body, "deptCheckStrictly", lang);
    Validate::reqString(*body, "status", lang);
    Validate::reqArray(*body, "menuIds", lang);
    Validate::length(*body, "roleName", 0, 30, lang);  // @MaxLength(30)
    roleService.addOrUpdate(req, *body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[role.add] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void RoleController::update(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:role:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    // 编辑必须带有效 roleId(>0)，否则 roleId=0/缺失会掉进 addOrUpdate 新增分支产生"误创建"副作用（@Type @IsNumber @Min(1)）
    Validate::reqIntRange(*body, "roleId", 1, LONG_MAX, lang);
    Validate::reqNonEmptyString(*body, "roleKey", lang);  // @IsNotEmpty：空串绕过唯一去重，入口挡掉
    Validate::length(*body, "roleName", 0, 30, lang);  // @MaxLength(30)
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[role.update] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void RoleController::remove(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                           std::string roleIds) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:role:remove", lang);
    roleService.remove(req, DbUtil::parseIdList(roleIds), DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[role.remove] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void RoleController::one(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                        std::string roleId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:role:query", lang);
    callback(Common::ok(roleService.findById(req, pathId(roleId, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[role.one] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
