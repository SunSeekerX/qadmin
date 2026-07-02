#include "modules/system/DeptController.h"

#include "common/Common.h"
#include "common/I18nCatalog.h"
#include "common/Authz.h"
#include "common/Validate.h"
#include "common/DbUtil.h"
#include "modules/system/DeptService.h"

using namespace drogon;

namespace {
DeptService deptService;

long pathId(const std::string& s, const std::string& lang) {
  try {
    return std::stol(s);
  } catch (const std::exception& e) {
    std::cerr << "[dept] bad path id: " << e.what() << '\n';
    throw ApiException(I18n::t("common.validation_failed", lang), 400);
  }
}
}  // namespace

void DeptController::add(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dept:add", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    Validate::reqString(*body, "deptName", lang);
    Validate::reqNumber(*body, "orderNum", lang);
    Validate::reqString(*body, "status", lang);
    Validate::reqNumber(*body, "parentId", lang);
    deptService.addOrUpdate(req, *body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dept.add] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DeptController::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dept:query", lang);
    callback(Common::ok(deptService.list(req, req->getParameter("deptName"), req->getParameter("status"))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dept.list] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DeptController::treeselect(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    // 用户新增/编辑表单调用，按 dept:query 或 user:add/edit 放行（对齐 NestJS）
    Authz::checkPermission(req, {"system:dept:query", "system:user:add", "system:user:edit"}, Authz::Logical::kOr,
                           lang);
    // 数据权限片段（deptAlias=dept userAlias=user，对齐 NestJS @DataScope 默认别名）
    std::string scope = Authz::dataScope(req, "dept", "user", lang);
    callback(Common::ok(deptService.treeselectByOrg(req, scope)));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dept.treeselect] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DeptController::roleDeptTreeselect(const HttpRequestPtr& req,
                                        std::function<void(const HttpResponsePtr&)>&& callback, std::string roleId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, {"system:role:query", "system:dept:query"}, Authz::Logical::kOr, lang);
    Json::Value data(Json::objectValue);
    data["depts"] = deptService.treeselect(req);
    Json::Value keys(Json::arrayValue);
    for (long k : deptService.getCheckedKeys(req, pathId(roleId, lang))) keys.append(static_cast<Json::Int64>(k));
    data["checkedKeys"] = keys;
    callback(Common::ok(data));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dept.roleDeptTreeselect] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DeptController::outList(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                            std::string deptId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dept:query", lang);
    callback(Common::ok(deptService.outList(req, pathId(deptId, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dept.outList] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DeptController::update(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dept:edit", lang);
    auto body = req->getJsonObject();
    if (!body) throw I18n::bizError("VALIDATION_FAILED", lang);
    deptService.addOrUpdate(req, *body, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dept.update] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DeptController::remove(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                           std::string deptId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dept:remove", lang);
    long id = pathId(deptId, lang);
    if (deptService.hasChildren(req, id)) throw ApiException(I18n::t("common.fail", lang), 500);  // 存在子部门
    deptService.remove(req, id, DbUtil::currentUserName(req));
    callback(Common::ok());
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dept.remove] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}

void DeptController::one(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback,
                        std::string deptId) {
  std::string lang = Common::reqLang(req);
  try {
    Authz::checkPermission(req, "system:dept:query", lang);
    callback(Common::ok(deptService.findRawById(req, pathId(deptId, lang))));
  } catch (const ApiException& e) {
    callback(Common::fail(e));
  } catch (const std::exception& e) {
    std::cerr << "[dept.one] " << e.what() << '\n';
    callback(Common::fail(ApiException(e.what(), 500)));
  }
}
