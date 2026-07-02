// 代码生成模板（纯函数）：GenTable + 列 → 各产物源码字符串
// 产物面向本仓技术栈：C++/Drogon 后端(Service .h/.cc + Controller .h/.cc，照 system 模块形态) + Vue3/ElementPlus + 菜单 SQL
// table/columns 均为 JSON 对象（camelCase 键），与 DbGen 取出的行一致
// 逐行对齐 NestJS gen_templates.ts + server_php GenTemplates.php 的产物结构（产物语言换成 C++）

#pragma once

#include <json/json.h>

#include <string>
#include <vector>

#include "modules/tool/GenUtils.h"

namespace GenTemplates {

struct Ctx {
  Json::Value table;
  Json::Value columns;
  std::string className;
  std::string entityVar;
  std::string businessName;
  std::string moduleName;
  std::string functionName;
  std::string routePath;
  std::string perm;
  Json::Value pk;
  std::string pkField;
  std::string pkColumn;
};

// 取 JSON 字符串字段（缺省安全）
inline std::string js(const Json::Value& v, const char* k, const std::string& def = "") {
  return v.isMember(k) && !v[k].isNull() ? v[k].asString() : def;
}

// 去单引号 + 换行（写入生成代码/SQL 前清洗，对齐 safe()）
inline std::string safe(const std::string& str) {
  std::string out;
  for (char c : str) {
    if (c == '\'') continue;
    if (c == '\n') {
      out.push_back(' ');
      continue;
    }
    out.push_back(c);
  }
  return out;
}

inline Ctx buildCtx(const Json::Value& table, const Json::Value& columns) {
  Ctx ctx;
  ctx.table = table;
  ctx.columns = columns;
  std::string tableName = js(table, "tableName");
  ctx.className = js(table, "className");
  if (ctx.className.empty()) ctx.className = GenUtils::toPascalCase(GenUtils::stripTablePrefix(tableName));
  ctx.businessName = js(table, "businessName");
  if (ctx.businessName.empty()) ctx.businessName = GenUtils::toCamelCase(GenUtils::stripTablePrefix(tableName));
  ctx.moduleName = js(table, "moduleName");
  if (ctx.moduleName.empty()) ctx.moduleName = "system";
  ctx.functionName = js(table, "functionName");
  if (ctx.functionName.empty()) ctx.functionName = js(table, "tableComment");
  if (ctx.functionName.empty()) ctx.functionName = ctx.className;
  // 主键：isPk='1' 优先，否则首列
  ctx.pk = Json::Value(Json::nullValue);
  for (const auto& col : columns) {
    if (js(col, "isPk", "0") == "1") {
      ctx.pk = col;
      break;
    }
  }
  if (ctx.pk.isNull() && columns.isArray() && !columns.empty()) ctx.pk = columns[0];
  ctx.entityVar = ctx.className.empty() ? "" : std::string(1, static_cast<char>(std::tolower(ctx.className[0]))) + ctx.className.substr(1);
  ctx.pkField = ctx.pk.isNull() ? "id" : js(ctx.pk, "javaField", "id");
  ctx.pkColumn = ctx.pk.isNull() ? "id" : js(ctx.pk, "columnName", "id");
  ctx.routePath = ctx.moduleName + "/" + ctx.businessName;
  ctx.perm = ctx.moduleName + ":" + ctx.businessName;
  return ctx;
}

// 业务列：剔除主键与基类列
inline std::vector<Json::Value> bizColumns(const Json::Value& columns) {
  std::vector<Json::Value> out;
  for (const auto& c : columns) {
    if (js(c, "isPk", "0") == "1") continue;
    if (GenUtils::isBaseColumn(js(c, "columnName"))) continue;
    out.push_back(c);
  }
  return out;
}

inline std::vector<Json::Value> filterCols(const Json::Value& columns, const char* flag) {
  std::vector<Json::Value> out;
  for (const auto& c : columns) {
    if (js(c, flag, "0") == "1" && js(c, "isPk", "0") != "1") out.push_back(c);
  }
  return out;
}

// ========== service 头文件（C++/Drogon，照 system 模块单例 + raw SQL 形态）==========
inline std::string renderServiceHeader(const Ctx& ctx) {
  const std::string& C = ctx.className;
  std::vector<std::string> l;
  l.push_back("// " + ctx.functionName + "服务 — raw SQL，单例。对齐本后端 system 模块风格（DbUtil quote/joinIds，时间存 UTC）");
  l.push_back("#pragma once");
  l.push_back("");
  l.push_back("#include <json/json.h>");
  l.push_back("");
  l.push_back("#include <string>");
  l.push_back("#include <vector>");
  l.push_back("");
  l.push_back("class " + C + "Service {");
  l.push_back(" public:");
  l.push_back("  static " + C + "Service& instance();");
  l.push_back("");
  l.push_back("  Json::Value list(const Json::Value& filter, long skip, long take);");
  l.push_back("  Json::Value findById(long " + ctx.pkField + ");");
  l.push_back("  void add(const Json::Value& body, const std::string& userName);");
  l.push_back("  void update(const Json::Value& body, const std::string& userName);");
  l.push_back("  void remove(const std::vector<long>& ids);");
  l.push_back("");
  l.push_back(" private:");
  l.push_back("  " + C + "Service() = default;");
  l.push_back("};");
  l.push_back("");
  std::string out;
  for (const auto& s : l) out += s + "\n";
  return out;
}

// ========== service 实现（C++/Drogon raw SQL）==========
inline std::string renderServiceImpl(const Ctx& ctx) {
  const std::string& C = ctx.className;
  std::string tableName = js(ctx.table, "tableName");
  auto writeCols = bizColumns(ctx.columns);  // 业务列均参与写入（与 list/详情列对齐）
  auto listCols = filterCols(ctx.columns, "isList");
  auto queryCols = filterCols(ctx.columns, "isQuery");

  std::vector<std::string> l;
  l.push_back("#include \"services/" + C + "Service.h\"");
  l.push_back("");
  l.push_back("#include <drogon/drogon.h>");
  l.push_back("");
  l.push_back("#include \"I18nCatalog.h\"");
  l.push_back("#include \"services/DbUtil.h\"");
  l.push_back("");
  l.push_back("using drogon::orm::Result;");
  l.push_back("using drogon::orm::Row;");
  l.push_back("");
  l.push_back("namespace {");
  l.push_back("std::string js(const Json::Value& b, const char* k, const std::string& def = \"\") {");
  l.push_back("  return b.isMember(k) && !b[k].isNull() ? b[k].asString() : def;");
  l.push_back("}");
  l.push_back("std::string strVal(const Row& row, const char* col) {");
  l.push_back("  return row[col].isNull() ? \"\" : row[col].as<std::string>();");
  l.push_back("}");
  l.push_back("}  // namespace");
  l.push_back("");
  l.push_back(C + "Service& " + C + "Service::instance() {");
  l.push_back("  static " + C + "Service inst;");
  l.push_back("  return inst;");
  l.push_back("}");
  l.push_back("");
  // list
  l.push_back("Json::Value " + C + "Service::list(const Json::Value& filter, long skip, long take) {");
  l.push_back("  std::string where = \"1=1\";");
  for (const auto& col : queryCols) {
    std::string cn = js(col, "columnName");
    std::string jf = js(col, "javaField");
    if (js(col, "queryType") == "LIKE") {
      l.push_back("  if (!js(filter, \"" + jf + "\").empty()) where += \" AND " + cn + " LIKE \" + DbUtil::quote(\"%\" + js(filter, \"" + jf + "\") + \"%\");");
    } else {
      l.push_back("  if (!js(filter, \"" + jf + "\").empty()) where += \" AND " + cn + " = \" + DbUtil::quote(js(filter, \"" + jf + "\"));");
    }
  }
  l.push_back("  auto db = DbUtil::db();");
  l.push_back("  Result cnt = db->execSqlSync(\"SELECT COUNT(*) AS total FROM " + tableName + " WHERE \" + where);");
  l.push_back("  long total = cnt[0][\"total\"].as<long>();");
  l.push_back("  Json::Value rows(Json::arrayValue);");
  l.push_back("  if (take > 0) {");
  l.push_back("    std::string sql = \"SELECT * FROM " + tableName + " WHERE \" + where + \" ORDER BY " + ctx.pkColumn + " DESC LIMIT \" + std::to_string(skip) + \", \" + std::to_string(take);");
  l.push_back("    Result r = db->execSqlSync(sql);");
  l.push_back("    for (const auto& row : r) {");
  l.push_back("      Json::Value o(Json::objectValue);");
  l.push_back("      o[\"" + ctx.pkField + "\"] = row[\"" + ctx.pkColumn + "\"].as<long>();");
  for (const auto& col : listCols) {
    std::string cn = js(col, "columnName");
    std::string jf = js(col, "javaField");
    l.push_back("      o[\"" + jf + "\"] = strVal(row, \"" + cn + "\");");
  }
  l.push_back("      o[\"createTime\"] = strVal(row, \"create_time\");");
  l.push_back("      rows.append(o);");
  l.push_back("    }");
  l.push_back("  }");
  l.push_back("  Json::Value data(Json::objectValue);");
  l.push_back("  data[\"rows\"] = rows;");
  l.push_back("  data[\"total\"] = static_cast<Json::Int64>(total);");
  l.push_back("  return data;");
  l.push_back("}");
  l.push_back("");
  // findById
  l.push_back("Json::Value " + C + "Service::findById(long " + ctx.pkField + ") {");
  l.push_back("  Result r = DbUtil::db()->execSqlSync(\"SELECT * FROM " + tableName + " WHERE " + ctx.pkColumn + " = ?\", " + ctx.pkField + ");");
  l.push_back("  if (r.empty()) return Json::Value(Json::nullValue);");
  l.push_back("  const Row& row = r[0];");
  l.push_back("  Json::Value o(Json::objectValue);");
  l.push_back("  o[\"" + ctx.pkField + "\"] = row[\"" + ctx.pkColumn + "\"].as<long>();");
  for (const auto& col : writeCols) {
    std::string cn = js(col, "columnName");
    std::string jf = js(col, "javaField");
    l.push_back("  o[\"" + jf + "\"] = strVal(row, \"" + cn + "\");");
  }
  l.push_back("  o[\"createTime\"] = strVal(row, \"create_time\");");
  l.push_back("  o[\"updateTime\"] = strVal(row, \"update_time\");");
  l.push_back("  return o;");
  l.push_back("}");
  l.push_back("");
  // add
  l.push_back("void " + C + "Service::add(const Json::Value& body, const std::string& userName) {");
  l.push_back("  std::string now = DbUtil::utcNow();");
  {
    std::string cols, vals;
    for (const auto& col : writeCols) {
      cols += js(col, "columnName") + ", ";
      vals += "?, ";
    }
    cols += "create_by, update_by, create_time, update_time";
    vals += "?, ?, ?, ?";
    l.push_back("  DbUtil::db()->execSqlSync(");
    l.push_back("      \"INSERT INTO " + tableName + " (" + cols + ") VALUES (" + vals + ")\",");
    std::string args;
    for (const auto& col : writeCols) args += "js(body, \"" + js(col, "javaField") + "\"), ";
    args += "userName, userName, now, now";
    l.push_back("      " + args + ");");
  }
  l.push_back("}");
  l.push_back("");
  // update
  l.push_back("void " + C + "Service::update(const Json::Value& body, const std::string& userName) {");
  l.push_back("  const std::string lang = Env::get().i18nDefaultLang;");
  l.push_back("  long id = body.isMember(\"" + ctx.pkField + "\") ? body[\"" + ctx.pkField + "\"].asInt64() : 0;");
  l.push_back("  Result r = DbUtil::db()->execSqlSync(\"SELECT " + ctx.pkColumn + " FROM " + tableName + " WHERE " + ctx.pkColumn + " = ?\", id);");
  l.push_back("  if (r.empty()) throw ApiException(I18n::t(\"common.fail\", lang), 500);  // " + ctx.functionName + "不存在");
  {
    std::string sets;
    for (const auto& col : writeCols) sets += js(col, "columnName") + "=?, ";
    sets += "update_by=?, update_time=?";
    l.push_back("  DbUtil::db()->execSqlSync(");
    l.push_back("      \"UPDATE " + tableName + " SET " + sets + " WHERE " + ctx.pkColumn + "=?\",");
    std::string args;
    for (const auto& col : writeCols) args += "js(body, \"" + js(col, "javaField") + "\"), ";
    args += "userName, DbUtil::utcNow(), id";
    l.push_back("      " + args + ");");
  }
  l.push_back("}");
  l.push_back("");
  // remove
  l.push_back("void " + C + "Service::remove(const std::vector<long>& ids) {");
  l.push_back("  if (ids.empty()) return;");
  l.push_back("  DbUtil::db()->execSqlSync(\"DELETE FROM " + tableName + " WHERE " + ctx.pkColumn + " IN (\" + DbUtil::joinIds(ids) + \")\");");
  l.push_back("}");
  l.push_back("");
  std::string out;
  for (const auto& s : l) out += s + "\n";
  return out;
}

// ========== controller 头（Drogon HttpController，宏注册路由，前缀 /api-cpp）==========
inline std::string renderControllerHeader(const Ctx& ctx) {
  const std::string& C = ctx.className;
  std::string base = "/api-cpp/" + ctx.routePath;
  std::vector<std::string> l;
  l.push_back("// " + ctx.functionName + "控制器 — 路由对齐 NestJS @Controller('" + ctx.routePath + "')，前缀 /api-cpp");
  l.push_back("// 固定路径(list)在 {id} 通配之前声明");
  l.push_back("#pragma once");
  l.push_back("");
  l.push_back("#include <drogon/HttpController.h>");
  l.push_back("");
  l.push_back("class " + C + "Controller : public drogon::HttpController<" + C + "Controller> {");
  l.push_back(" public:");
  l.push_back("  METHOD_LIST_BEGIN");
  l.push_back("  ADD_METHOD_TO(" + C + "Controller::list, \"" + base + "/list\", drogon::Get, \"JwtAuthFilter\");");
  l.push_back("  ADD_METHOD_TO(" + C + "Controller::add, \"" + base + "\", drogon::Post, \"JwtAuthFilter\");");
  l.push_back("  ADD_METHOD_TO(" + C + "Controller::update, \"" + base + "\", drogon::Put, \"JwtAuthFilter\");");
  l.push_back("  ADD_METHOD_TO(" + C + "Controller::remove, \"" + base + "/{ids}\", drogon::Delete, \"JwtAuthFilter\");");
  l.push_back("  ADD_METHOD_TO(" + C + "Controller::one, \"" + base + "/{id}\", drogon::Get, \"JwtAuthFilter\");");
  l.push_back("  METHOD_LIST_END");
  l.push_back("");
  l.push_back("  void list(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);");
  l.push_back("  void add(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);");
  l.push_back("  void update(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback);");
  l.push_back("  void remove(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback, std::string ids);");
  l.push_back("  void one(const drogon::HttpRequestPtr& req, std::function<void(const drogon::HttpResponsePtr&)>&& callback, std::string id);");
  l.push_back("};");
  l.push_back("");
  std::string out;
  for (const auto& s : l) out += s + "\n";
  return out;
}

// ========== controller 实现（薄壳：Authz 校验 + 调 Service + Common 信封）==========
inline std::string renderControllerImpl(const Ctx& ctx) {
  const std::string& C = ctx.className;
  std::string var = ctx.businessName;
  auto queryCols = filterCols(ctx.columns, "isQuery");
  std::vector<std::string> l;
  l.push_back("#include \"controllers/" + C + "Controller.h\"");
  l.push_back("");
  l.push_back("#include \"Common.h\"");
  l.push_back("#include \"I18nCatalog.h\"");
  l.push_back("#include \"services/Authz.h\"");
  l.push_back("#include \"services/DbUtil.h\"");
  l.push_back("#include \"services/" + C + "Service.h\"");
  l.push_back("");
  l.push_back("using namespace drogon;");
  l.push_back("");
  l.push_back("namespace {");
  l.push_back("long pathId(const std::string& s, const std::string& lang) {");
  l.push_back("  try {");
  l.push_back("    return std::stol(s);");
  l.push_back("  } catch (const std::exception& e) {");
  l.push_back("    std::cerr << \"[" + var + "] bad path id: \" << e.what() << '\\n';");
  l.push_back("    throw ApiException(I18n::t(\"common.validation_failed\", lang), 400);");
  l.push_back("  }");
  l.push_back("}");
  l.push_back("}  // namespace");
  l.push_back("");
  // list
  l.push_back("void " + C + "Controller::list(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {");
  l.push_back("  std::string lang = Common::reqLang(req);");
  l.push_back("  try {");
  l.push_back("    Authz::checkPermission(req, \"" + ctx.perm + ":query\", lang);");
  l.push_back("    auto page = DbUtil::page(req);");
  l.push_back("    Json::Value filter(Json::objectValue);");
  for (const auto& col : queryCols) {
    std::string jf = js(col, "javaField");
    l.push_back("    filter[\"" + jf + "\"] = req->getParameter(\"" + jf + "\");");
  }
  l.push_back("    callback(Common::ok(" + C + "Service::instance().list(filter, page.skip, page.take)));");
  l.push_back("  } catch (const ApiException& e) {");
  l.push_back("    callback(Common::fail(e));");
  l.push_back("  } catch (const std::exception& e) {");
  l.push_back("    std::cerr << \"[" + var + ".list] \" << e.what() << '\\n';");
  l.push_back("    callback(Common::fail(ApiException(e.what(), 500)));");
  l.push_back("  }");
  l.push_back("}");
  l.push_back("");
  // add
  l.push_back("void " + C + "Controller::add(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {");
  l.push_back("  std::string lang = Common::reqLang(req);");
  l.push_back("  try {");
  l.push_back("    Authz::checkPermission(req, \"" + ctx.perm + ":add\", lang);");
  l.push_back("    auto body = req->getJsonObject();");
  l.push_back("    if (!body) throw I18n::bizError(\"VALIDATION_FAILED\", lang);");
  l.push_back("    " + C + "Service::instance().add(*body, DbUtil::currentUserName(req));");
  l.push_back("    callback(Common::ok());");
  l.push_back("  } catch (const ApiException& e) {");
  l.push_back("    callback(Common::fail(e));");
  l.push_back("  } catch (const std::exception& e) {");
  l.push_back("    std::cerr << \"[" + var + ".add] \" << e.what() << '\\n';");
  l.push_back("    callback(Common::fail(ApiException(e.what(), 500)));");
  l.push_back("  }");
  l.push_back("}");
  l.push_back("");
  // update
  l.push_back("void " + C + "Controller::update(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback) {");
  l.push_back("  std::string lang = Common::reqLang(req);");
  l.push_back("  try {");
  l.push_back("    Authz::checkPermission(req, \"" + ctx.perm + ":edit\", lang);");
  l.push_back("    auto body = req->getJsonObject();");
  l.push_back("    if (!body) throw I18n::bizError(\"VALIDATION_FAILED\", lang);");
  l.push_back("    " + C + "Service::instance().update(*body, DbUtil::currentUserName(req));");
  l.push_back("    callback(Common::ok());");
  l.push_back("  } catch (const ApiException& e) {");
  l.push_back("    callback(Common::fail(e));");
  l.push_back("  } catch (const std::exception& e) {");
  l.push_back("    std::cerr << \"[" + var + ".update] \" << e.what() << '\\n';");
  l.push_back("    callback(Common::fail(ApiException(e.what(), 500)));");
  l.push_back("  }");
  l.push_back("}");
  l.push_back("");
  // remove
  l.push_back("void " + C + "Controller::remove(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback, std::string ids) {");
  l.push_back("  std::string lang = Common::reqLang(req);");
  l.push_back("  try {");
  l.push_back("    Authz::checkPermission(req, \"" + ctx.perm + ":remove\", lang);");
  l.push_back("    " + C + "Service::instance().remove(DbUtil::parseIdList(ids));");
  l.push_back("    callback(Common::ok());");
  l.push_back("  } catch (const ApiException& e) {");
  l.push_back("    callback(Common::fail(e));");
  l.push_back("  } catch (const std::exception& e) {");
  l.push_back("    std::cerr << \"[" + var + ".remove] \" << e.what() << '\\n';");
  l.push_back("    callback(Common::fail(ApiException(e.what(), 500)));");
  l.push_back("  }");
  l.push_back("}");
  l.push_back("");
  // one
  l.push_back("void " + C + "Controller::one(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& callback, std::string id) {");
  l.push_back("  std::string lang = Common::reqLang(req);");
  l.push_back("  try {");
  l.push_back("    Authz::checkPermission(req, \"" + ctx.perm + ":query\", lang);");
  l.push_back("    callback(Common::ok(" + C + "Service::instance().findById(pathId(id, lang))));");
  l.push_back("  } catch (const ApiException& e) {");
  l.push_back("    callback(Common::fail(e));");
  l.push_back("  } catch (const std::exception& e) {");
  l.push_back("    std::cerr << \"[" + var + ".one] \" << e.what() << '\\n';");
  l.push_back("    callback(Common::fail(ApiException(e.what(), 500)));");
  l.push_back("  }");
  l.push_back("}");
  l.push_back("");
  std::string out;
  for (const auto& s : l) out += s + "\n";
  return out;
}

// ========== 前端 api（就地 http_api.js，目标 C++ 后端，URL 带 /api-cpp 前缀）==========
inline std::string renderApi(const Ctx& ctx) {
  const std::string& C = ctx.className;
  std::string p = "api-cpp/" + ctx.routePath;
  std::vector<std::string> l;
  l.push_back("import request from '@/libs/request'");
  l.push_back("");
  l.push_back("// " + ctx.functionName);
  l.push_back("export const list" + C + " = (params) => request({ url: '/" + p + "/list', method: 'GET', params })");
  l.push_back("export const get" + C + " = (id) => request({ url: `/" + p + "/${id}`, method: 'GET' })");
  l.push_back("export const add" + C + " = (data) => request({ url: '/" + p + "', method: 'POST', data })");
  l.push_back("export const update" + C + " = (data) => request({ url: '/" + p + "', method: 'PUT', data })");
  l.push_back("export const del" + C + " = (ids) => request({ url: `/" + p + "/${ids}`, method: 'DELETE' })");
  l.push_back("");
  std::string out;
  for (const auto& s : l) out += s + "\n";
  return out;
}

// ========== 前端 Vue 页面（Element Plus + script setup）==========
inline std::string renderVue(const Ctx& ctx) {
  const std::string& C = ctx.className;
  auto queryCols = filterCols(ctx.columns, "isQuery");
  auto listCols = filterCols(ctx.columns, "isList");
  std::vector<Json::Value> formCols;
  for (const auto& c : ctx.columns) {
    if (js(c, "isPk", "0") == "1") continue;
    if (js(c, "isInsert", "0") == "1" || js(c, "isEdit", "0") == "1") formCols.push_back(c);
  }
  std::vector<std::string> l;
  l.push_back("<template>");
  l.push_back("  <div class=\"app-container\">");
  l.push_back("    <el-form :model=\"queryParams\" ref=\"queryRef\" :inline=\"true\" v-show=\"showSearch\">");
  for (const auto& col : queryCols) {
    std::string jf = js(col, "javaField");
    std::string cc = safe(js(col, "columnComment"));
    l.push_back("      <el-form-item label=\"" + cc + "\" prop=\"" + jf + "\">");
    l.push_back("        <el-input v-model=\"queryParams." + jf + "\" placeholder=\"请输入" + cc + "\" clearable @keyup.enter=\"handleQuery\" />");
    l.push_back("      </el-form-item>");
  }
  l.push_back("      <el-form-item>");
  l.push_back("        <el-button type=\"primary\" icon=\"Search\" @click=\"handleQuery\">搜索</el-button>");
  l.push_back("        <el-button icon=\"Refresh\" @click=\"resetQuery\">重置</el-button>");
  l.push_back("      </el-form-item>");
  l.push_back("    </el-form>");
  l.push_back("    <el-row :gutter=\"10\" class=\"mb8\">");
  l.push_back("      <el-col :span=\"1.5\"><el-button type=\"primary\" plain icon=\"Plus\" @click=\"handleAdd\" v-hasPermi=\"['" + ctx.perm + ":add']\">新增</el-button></el-col>");
  l.push_back("      <el-col :span=\"1.5\"><el-button type=\"danger\" plain icon=\"Delete\" :disabled=\"!ids.length\" @click=\"handleDelete()\" v-hasPermi=\"['" + ctx.perm + ":remove']\">删除</el-button></el-col>");
  l.push_back("    </el-row>");
  l.push_back("    <el-table v-loading=\"loading\" :data=\"list\" @selection-change=\"handleSelectionChange\">");
  l.push_back("      <el-table-column type=\"selection\" width=\"55\" align=\"center\" />");
  for (const auto& col : listCols) {
    std::string jf = js(col, "javaField");
    std::string cc = safe(js(col, "columnComment"));
    l.push_back("      <el-table-column label=\"" + cc + "\" align=\"center\" prop=\"" + jf + "\" />");
  }
  l.push_back("      <el-table-column label=\"操作\" align=\"center\" width=\"160\">");
  l.push_back("        <template #default=\"scope\">");
  l.push_back("          <el-button link type=\"primary\" icon=\"Edit\" @click=\"handleUpdate(scope.row)\" v-hasPermi=\"['" + ctx.perm + ":edit']\">修改</el-button>");
  l.push_back("          <el-button link type=\"primary\" icon=\"Delete\" @click=\"handleDelete(scope.row)\" v-hasPermi=\"['" + ctx.perm + ":remove']\">删除</el-button>");
  l.push_back("        </template>");
  l.push_back("      </el-table-column>");
  l.push_back("    </el-table>");
  l.push_back("    <pagination v-show=\"total > 0\" :total=\"total\" v-model:page=\"queryParams.pageNum\" v-model:limit=\"queryParams.pageSize\" @pagination=\"getList\" />");
  l.push_back("    <el-dialog :title=\"title\" v-model=\"open\" width=\"500px\" append-to-body>");
  l.push_back("      <el-form ref=\"formRef\" :model=\"form\" :rules=\"rules\" label-width=\"100px\">");
  for (const auto& col : formCols) {
    std::string jf = js(col, "javaField");
    std::string cc = safe(js(col, "columnComment"));
    l.push_back("        <el-form-item label=\"" + cc + "\" prop=\"" + jf + "\">");
    if (js(col, "htmlType") == "textarea") {
      l.push_back("          <el-input v-model=\"form." + jf + "\" type=\"textarea\" placeholder=\"请输入" + cc + "\" />");
    } else {
      l.push_back("          <el-input v-model=\"form." + jf + "\" placeholder=\"请输入" + cc + "\" />");
    }
    l.push_back("        </el-form-item>");
  }
  l.push_back("      </el-form>");
  l.push_back("      <template #footer>");
  l.push_back("        <el-button type=\"primary\" @click=\"submitForm\">确 定</el-button>");
  l.push_back("        <el-button @click=\"cancel\">取 消</el-button>");
  l.push_back("      </template>");
  l.push_back("    </el-dialog>");
  l.push_back("  </div>");
  l.push_back("</template>");
  l.push_back("");
  l.push_back("<script setup>");
  l.push_back("import { list" + C + ", get" + C + ", add" + C + ", update" + C + ", del" + C + " } from './http_api'");
  l.push_back("");
  l.push_back("const { proxy } = getCurrentInstance()");
  l.push_back("const list = ref([])");
  l.push_back("const open = ref(false)");
  l.push_back("const loading = ref(true)");
  l.push_back("const showSearch = ref(true)");
  l.push_back("const ids = ref([])");
  l.push_back("const total = ref(0)");
  l.push_back("const title = ref('')");
  std::string qInit;
  for (size_t i = 0; i < queryCols.size(); ++i) qInit += (i ? ", " : "") + js(queryCols[i], "javaField") + ": undefined";
  l.push_back("const queryParams = ref({ pageNum: 1, pageSize: 10" + std::string(qInit.empty() ? "" : ", " + qInit) + " })");
  l.push_back("const form = ref({})");
  l.push_back("const formRef = ref()");
  l.push_back("const queryRef = ref()");
  l.push_back("const rules = {}");
  l.push_back("");
  l.push_back("function getList() {");
  l.push_back("  loading.value = true");
  l.push_back("  list" + C + "(queryParams.value).then((response) => {");
  l.push_back("    list.value = response.data.rows");
  l.push_back("    total.value = response.data.total");
  l.push_back("    loading.value = false");
  l.push_back("  })");
  l.push_back("}");
  l.push_back("function handleQuery() { queryParams.value.pageNum = 1; getList() }");
  l.push_back("function resetQuery() { proxy.resetForm(\"queryRef\"); handleQuery() }");
  l.push_back("function handleSelectionChange(selection) { ids.value = selection.map((item) => item." + ctx.pkField + ") }");
  l.push_back("function reset() { form.value = {}; proxy.resetForm(\"formRef\") }");
  l.push_back("function cancel() { open.value = false; reset() }");
  l.push_back("function handleAdd() { reset(); open.value = true; title.value = \"新增" + ctx.functionName + "\" }");
  l.push_back("function handleUpdate(row) {");
  l.push_back("  reset()");
  l.push_back("  get" + C + "(row." + ctx.pkField + ").then((response) => { form.value = response.data; open.value = true; title.value = \"修改" + ctx.functionName + "\" })");
  l.push_back("}");
  l.push_back("function submitForm() {");
  l.push_back("  formRef.value.validate((valid) => {");
  l.push_back("    if (!valid) return");
  l.push_back("    const action = form.value." + ctx.pkField + " ? update" + C + " : add" + C);
  l.push_back("    action(form.value).then(() => {");
  l.push_back("      proxy.$modal.msgSuccess(form.value." + ctx.pkField + " ? \"修改成功\" : \"新增成功\")");
  l.push_back("      open.value = false");
  l.push_back("      getList()");
  l.push_back("    })");
  l.push_back("  })");
  l.push_back("}");
  l.push_back("function handleDelete(row) {");
  l.push_back("  const delIds = row ? [row." + ctx.pkField + "] : ids.value");
  l.push_back("  proxy.$modal.confirm(\"确认删除选中的" + ctx.functionName + "？\").then(() => {");
  l.push_back("    return del" + C + "(delIds.join(\",\"))");
  l.push_back("  }).then(() => { getList(); proxy.$modal.msgSuccess(\"删除成功\") }).catch(() => {})");
  l.push_back("}");
  l.push_back("");
  l.push_back("getList()");
  l.push_back("</script>");
  l.push_back("");
  std::string out;
  for (const auto& s : l) out += s + "\n";
  return out;
}

// ========== 菜单 SQL ==========
inline std::string renderSql(const Ctx& ctx) {
  int parent = ctx.table.isMember("parentMenuId") && !ctx.table["parentMenuId"].isNull() ? ctx.table["parentMenuId"].asInt() : 0;
  std::vector<std::string> l;
  l.push_back("-- " + ctx.functionName + " 菜单与按钮权限（菜单ID 请按本项目实际取值调整，避免冲突）");
  l.push_back("-- 目录/菜单(C)：path 用业务名，component 指向 views 下页面");
  l.push_back("INSERT INTO `sys_menu` (`menu_name`, `parent_menu_id`, `order_num`, `path`, `component`, `menu_type`, `perms`, `icon`)");
  l.push_back("VALUES ('" + ctx.functionName + "', " + std::to_string(parent) + ", 1, '" + ctx.businessName + "', '" + ctx.moduleName + "/" + ctx.businessName + "/index', 'C', '" + ctx.perm + ":list', '#');");
  l.push_back("-- 按钮权限(F)：parent_menu_id 改成上面新建菜单的 menu_id");
  l.push_back("-- INSERT INTO `sys_menu` (`menu_name`,`parent_menu_id`,`order_num`,`menu_type`,`perms`) VALUES");
  l.push_back("--   ('" + ctx.functionName + "查询', @menuId, 1, 'F', '" + ctx.perm + ":query'),");
  l.push_back("--   ('" + ctx.functionName + "新增', @menuId, 2, 'F', '" + ctx.perm + ":add'),");
  l.push_back("--   ('" + ctx.functionName + "修改', @menuId, 3, 'F', '" + ctx.perm + ":edit'),");
  l.push_back("--   ('" + ctx.functionName + "删除', @menuId, 4, 'F', '" + ctx.perm + ":remove');");
  l.push_back("");
  std::string out;
  for (const auto& s : l) out += s + "\n";
  return out;
}

// 生成全部产物：返回 { 相对路径: 源码 }（后端 C++/Drogon，前端 Vue3）
inline Json::Value renderAll(const Json::Value& table, const Json::Value& columns) {
  Ctx ctx = buildCtx(table, columns);
  std::string base = ctx.moduleName + "/" + ctx.businessName;
  const std::string& C = ctx.className;
  Json::Value files(Json::objectValue);
  // 后端：拷入 servers_ref/server_cpp/src/{services,controllers}
  files["server_cpp/services/" + C + "Service.h"] = renderServiceHeader(ctx);
  files["server_cpp/services/" + C + "Service.cc"] = renderServiceImpl(ctx);
  files["server_cpp/controllers/" + C + "Controller.h"] = renderControllerHeader(ctx);
  files["server_cpp/controllers/" + C + "Controller.cc"] = renderControllerImpl(ctx);
  // 前端：server_admin_ui/src/views/<module>/<business>/
  files["ui/views/" + base + "/index.vue"] = renderVue(ctx);
  files["ui/views/" + base + "/http_api.js"] = renderApi(ctx);
  // 菜单 + 权限 SQL
  files["sql/" + ctx.businessName + "_menu.sql"] = renderSql(ctx);
  return files;
}

}  // namespace GenTemplates
