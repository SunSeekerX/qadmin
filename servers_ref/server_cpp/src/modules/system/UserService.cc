#include "modules/system/UserService.h"

#include <drogon/drogon.h>

#include <algorithm>
#include <set>

#include "common/BcryptUtil.h"
#include "common/I18nCatalog.h"
#include "common/DbUtil.h"
#include "common/RedisKeys.h"
#include "common/RedisUtil.h"
#include "modules/login/SessionCache.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace {
constexpr long kSuperAdminUserId = 1;

std::string js(const Json::Value& b, const char* k, const std::string& def = "") {
  return b.isMember(k) && !b[k].isNull() ? b[k].asString() : def;
}
long ji(const Json::Value& b, const char* k, long def = 0) {
  return b.isMember(k) && !b[k].isNull() ? b[k].asInt64() : def;
}
std::vector<long> jarr(const Json::Value& b, const char* k) {
  std::vector<long> out;
  if (b.isMember(k) && b[k].isArray())
    for (const auto& v : b[k]) out.push_back(v.asInt64());
  return out;
}
}  // namespace

void UserService::assertNotSuperAdminUser(long userId) {
  if (userId == kSuperAdminUserId)
    throw ApiException(I18n::t("common.forbidden", Env::get().i18nDefaultLang), 500);  // 超管账号受保护
}

void UserService::assertNoSuperAdminRole(const std::vector<long>& roleIds) {
  if (roleIds.empty()) return;
  // 忽略租户读，防绕过角色锚点（对齐 NestJS assertNoSuperAdminRole）
  Result r = DbUtil::db()->execSqlSync(
      "SELECT 1 FROM sys_role WHERE (role_key = 'admin' OR role_id = 1) AND role_id IN (" + DbUtil::joinIds(roleIds) +
      ") LIMIT 1");
  if (!r.empty()) throw ApiException(I18n::t("common.forbidden", Env::get().i18nDefaultLang), 500);
}

bool UserService::existsByUserName(const drogon::HttpRequestPtr& req, const std::string& userName, long excludeUserId) {
  std::string sql = "SELECT user_id FROM sys_user WHERE user_name = ? AND del_flag = '0'" +
                    DbUtil::tenantAnd("sys_user", req);
  Result r = DbUtil::db()->execSqlSync(sql, userName);
  for (const auto& row : r)
    if (row["user_id"].as<long>() != excludeUserId) return true;
  return false;
}

std::vector<long> UserService::loadRoleIds(long userId) {
  Result r = DbUtil::db()->execSqlSync("SELECT role_id FROM sys_user_role WHERE user_id = ?", userId);
  std::vector<long> ids;
  for (const auto& row : r) ids.push_back(row["role_id"].as<long>());
  return ids;
}

std::vector<long> UserService::loadPostIds(long userId) {
  Result r = DbUtil::db()->execSqlSync("SELECT post_id FROM sys_user_post WHERE user_id = ?", userId);
  std::vector<long> ids;
  for (const auto& row : r) ids.push_back(row["post_id"].as<long>());
  return ids;
}

void UserService::writeRolesPosts(long userId, const std::vector<long>& roleIds, const std::vector<long>& postIds) {
  auto db = DbUtil::db();
  db->execSqlSync("DELETE FROM sys_user_post WHERE user_id = ?", userId);
  db->execSqlSync("DELETE FROM sys_user_role WHERE user_id = ?", userId);
  if (!postIds.empty()) {
    std::string sql = "INSERT INTO sys_user_post (user_id, post_id) VALUES ";
    for (size_t i = 0; i < postIds.size(); ++i)
      sql += (i ? "," : "") + std::string("(") + std::to_string(userId) + "," + std::to_string(postIds[i]) + ")";
    db->execSqlSync(sql);
  }
  if (!roleIds.empty()) {
    std::string sql = "INSERT INTO sys_user_role (user_id, role_id) VALUES ";
    for (size_t i = 0; i < roleIds.size(); ++i)
      sql += (i ? "," : "") + std::string("(") + std::to_string(userId) + "," + std::to_string(roleIds[i]) + ")";
    db->execSqlSync(sql);
  }
}

Json::Value UserService::list(const drogon::HttpRequestPtr& req, const std::string& userName,
                              const std::string& phonenumber, const std::string& status, long deptId,
                              const std::string& dataScopeSql, long roleId, bool reverse, long skip, long take) {
  // 主表 user，inner join user2 ON user.create_by=user2.user_name（数据权限片段引用 user2/dept）
  std::string from =
      " FROM sys_user user INNER JOIN sys_user user2 ON user.create_by = user2.user_name ";
  std::string where = " WHERE user.del_flag = '0'";
  if (!userName.empty()) where += " AND user.user_name LIKE " + DbUtil::quote("%" + userName + "%");
  if (!phonenumber.empty()) where += " AND user.phonenumber LIKE " + DbUtil::quote("%" + phonenumber + "%");
  if (!status.empty()) where += " AND user.status = " + DbUtil::quote(status);
  where += DbUtil::tenantAnd("user", req);

  if (deptId > 0) {
    from +=
        "INNER JOIN sys_dept dept ON dept.dept_id = user.dept_dept_id AND concat('.',dept.mpath) like '%." +
        std::to_string(deptId) + ".%' ";
  } else {
    from += "LEFT JOIN sys_dept dept ON dept.dept_id = user.dept_dept_id ";
  }
  if (roleId > 0 && !reverse) {
    from += "INNER JOIN sys_user_role ur ON ur.user_id = user.user_id INNER JOIN sys_role role ON role.role_id = "
            "ur.role_id AND role.role_id = " +
            std::to_string(roleId) + " AND role.del_flag = '0' ";
  }
  if (roleId > 0 && reverse) {
    where += " AND user.user_id NOT IN (SELECT u2.user_id FROM sys_user u2 LEFT JOIN sys_user_role ur2 ON "
             "ur2.user_id = u2.user_id LEFT JOIN sys_role role2 ON role2.role_id = ur2.role_id WHERE role2.role_id = " +
             std::to_string(roleId) + ")";
  }
  if (!dataScopeSql.empty()) where += " AND " + dataScopeSql;

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(DISTINCT user.user_id) AS total" + from + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT user.user_id, user.user_name, user.nick_name, user.email, user.phonenumber, user.sex, user.avatar, "
      "user.status, user.create_time, user.dept_dept_id, dept.dept_name AS dept_name" +
      from + where + " GROUP BY user.user_id ORDER BY user.create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);

  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["userId"] = row["user_id"].as<long>();
    o["userName"] = row["user_name"].as<std::string>();
    o["nickName"] = row["nick_name"].as<std::string>();
    o["email"] = row["email"].isNull() ? "" : row["email"].as<std::string>();
    o["phonenumber"] = row["phonenumber"].isNull() ? "" : row["phonenumber"].as<std::string>();
    o["sex"] = row["sex"].isNull() ? "" : row["sex"].as<std::string>();
    o["avatar"] = row["avatar"].isNull() ? "" : row["avatar"].as<std::string>();
    o["status"] = row["status"].as<std::string>();
    o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
    if (!row["dept_dept_id"].isNull()) {
      o["deptId"] = row["dept_dept_id"].as<long>();
      Json::Value dept(Json::objectValue);
      dept["deptId"] = row["dept_dept_id"].as<long>();
      dept["deptName"] = row["dept_name"].isNull() ? "" : row["dept_name"].as<std::string>();
      o["dept"] = dept;
    }
    rows.append(o);
  }
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

Json::Value UserService::listAllRoles(const drogon::HttpRequestPtr& req) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT role_id, role_name, role_key, role_sort, status, create_by, create_time, remark FROM sys_role "
      "WHERE del_flag = '0'" +
          DbUtil::tenantAnd("sys_role", req) + " ORDER BY role_sort ASC, create_time ASC");
  Json::Value arr(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["roleId"] = row["role_id"].as<long>();
    o["roleName"] = row["role_name"].as<std::string>();
    o["roleKey"] = row["role_key"].as<std::string>();
    o["roleSort"] = row["role_sort"].as<int>();
    o["status"] = row["status"].as<std::string>();
    o["createBy"] = row["create_by"].as<std::string>();
    o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
    o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
    arr.append(o);
  }
  return arr;
}

Json::Value UserService::userAllInfo(const drogon::HttpRequestPtr& req, long userId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT user.user_id, user.user_name, user.nick_name, user.email, user.phonenumber, user.sex, user.avatar, "
      "user.status, user.create_time, user.dept_dept_id, dept.dept_id AS d_id, dept.dept_name AS dept_name "
      "FROM sys_user user LEFT JOIN sys_dept dept ON dept.dept_id = user.dept_dept_id AND dept.del_flag = '0' "
      "WHERE user.user_id = ?" +
          DbUtil::tenantAnd("user", req),
      userId);
  if (r.empty()) return Json::Value(Json::nullValue);
  const Row& row = r[0];
  Json::Value u(Json::objectValue);
  u["userId"] = row["user_id"].as<long>();
  u["userName"] = row["user_name"].as<std::string>();
  u["nickName"] = row["nick_name"].as<std::string>();
  u["email"] = row["email"].isNull() ? "" : row["email"].as<std::string>();
  u["phonenumber"] = row["phonenumber"].isNull() ? "" : row["phonenumber"].as<std::string>();
  u["sex"] = row["sex"].isNull() ? "" : row["sex"].as<std::string>();
  u["avatar"] = row["avatar"].isNull() ? "" : row["avatar"].as<std::string>();
  u["status"] = row["status"].as<std::string>();
  u["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  if (!row["dept_dept_id"].isNull()) {
    u["deptId"] = row["dept_dept_id"].as<long>();
    if (!row["d_id"].isNull()) {
      Json::Value dept(Json::objectValue);
      dept["deptId"] = row["d_id"].as<long>();
      dept["deptName"] = row["dept_name"].isNull() ? "" : row["dept_name"].as<std::string>();
      u["dept"] = dept;
    }
  }
  // 角色对象
  Result roleRows = DbUtil::db()->execSqlSync(
      "SELECT r.role_id, r.role_name, r.role_key FROM sys_role r INNER JOIN sys_user_role ur ON ur.role_id = "
      "r.role_id WHERE ur.user_id = ? AND r.del_flag = '0'",
      userId);
  Json::Value roles(Json::arrayValue);
  for (const auto& rr : roleRows) {
    Json::Value o(Json::objectValue);
    o["roleId"] = rr["role_id"].as<long>();
    o["roleName"] = rr["role_name"].as<std::string>();
    o["roleKey"] = rr["role_key"].as<std::string>();
    roles.append(o);
  }
  u["roles"] = roles;
  // 岗位对象
  Result postRows = DbUtil::db()->execSqlSync(
      "SELECT p.post_id, p.post_name, p.post_code FROM sys_post p INNER JOIN sys_user_post up ON up.post_id = "
      "p.post_id WHERE up.user_id = ?",
      userId);
  Json::Value posts(Json::arrayValue);
  for (const auto& pr : postRows) {
    Json::Value o(Json::objectValue);
    o["postId"] = pr["post_id"].as<long>();
    o["postName"] = pr["post_name"].as<std::string>();
    o["postCode"] = pr["post_code"].as<std::string>();
    posts.append(o);
  }
  u["posts"] = posts;
  return u;
}

void UserService::addUser(const drogon::HttpRequestPtr& req, const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  if (existsByUserName(req, js(body, "userName"), 0)) throw ApiException(I18n::t("common.fail", lang), 500);  // 用户名已存在
  auto roleIds = jarr(body, "roleIds");
  auto postIds = jarr(body, "postIds");
  assertNoSuperAdminRole(roleIds);

  long deptId = ji(body, "deptId", 0);
  std::string deptCol = deptId ? std::to_string(deptId) : "NULL";
  std::string hashed = BcryptUtil::hashPassword(js(body, "password"));
  std::string now = DbUtil::utcNow();
  int tenantId = DbUtil::currentTenantId(req);

  // 用户串全部 ? 绑定；可空列 NULLIF(?, '')；dept_dept_id/tenant_id 数字内联
  Result r = DbUtil::db()->execSqlSync(
      "INSERT INTO sys_user (user_name, nick_name, user_type, email, phonenumber, sex, avatar, password, salt, "
      "status, del_flag, login_ip, allow_multi_session, dept_dept_id, tenant_id, create_by, update_by, "
      "create_time, update_time, remark) VALUES (?, ?, '00', NULLIF(?, ''), NULLIF(?, ''), ?, '', ?, '', ?, '0', "
      "'', 0, " +
          deptCol + ", " + std::to_string(tenantId) + ", ?, ?, ?, ?, ?)",
      js(body, "userName"), js(body, "nickName"), js(body, "email"), js(body, "phonenumber"), js(body, "sex", "0"),
      hashed, js(body, "status", "0"), userName, userName, now, now, js(body, "remark"));
  long userId = r.insertId();
  writeRolesPosts(userId, roleIds, postIds);
}

// 批量导入（对齐 NestJS insert）：先 validAccountCount 租户配额校验 + 全量行校验 + bcrypt 组装，
// 再在单个事务内多行 INSERT（>1000 分片，整批原子——任一分片失败回滚全部，不留半批）；不写角色/岗位关联
void UserService::insert(const drogon::HttpRequestPtr& req, const Json::Value& rows, const std::string& userName) {
  if (!rows.isArray() || rows.empty()) return;
  int tenantId = DbUtil::currentTenantId(req);
  std::string now = DbUtil::utcNow();

  // 租户账号数上限校验（对齐 NestJS validAccountCount）：多租户开启且非系统租户(0)、配置了 account_count>0 才校验
  if (Env::get().tenantEnable && tenantId != 0) {
    auto db0 = DbUtil::db();
    Result tr = db0->execSqlSync("SELECT account_count FROM sys_tenant WHERE tenant_id = ? AND del_flag = '0'",
                                 tenantId);
    if (!tr.empty() && !tr[0]["account_count"].isNull()) {
      long cap = tr[0]["account_count"].as<long>();
      if (cap > 0) {
        Result cur = db0->execSqlSync("SELECT COUNT(*) AS n FROM sys_user WHERE tenant_id = ? AND del_flag = '0'",
                                      tenantId);
        long current = cur[0]["n"].as<long>();
        if (current + static_cast<long>(rows.size()) > cap)
          throw ApiException("当前租户账号数已达上限（" + std::to_string(cap) + "），无法新增", 500);
      }
    }
  }

  // 第一阶段：全量校验 + 组装（任一行非法/重名直接抛出，不写库；批内重名也拦截）
  struct Prepared {
    std::string userName, nickName, email, phonenumber, sex, status, remark, hashed;
  };
  std::vector<Prepared> prepared;
  prepared.reserve(rows.size());
  std::set<std::string> batchNames;
  for (const auto& row : rows) {
    std::string uname = js(row, "userName");
    std::string pwd = js(row, "password");
    std::string nick = js(row, "nickName");
    if (uname.empty() || pwd.empty() || nick.empty())
      throw ApiException("用户账号、用户昵称、用户密码不能为空", 500);
    if (batchNames.count(uname) || existsByUserName(req, uname, 0))
      throw ApiException("用户账号已存在，请检查", 500);
    batchNames.insert(uname);
    Prepared p;
    p.userName = uname;
    p.nickName = nick;
    p.email = js(row, "email");
    p.phonenumber = js(row, "phonenumber");
    p.sex = js(row, "sex", "0");
    p.status = js(row, "status", "0");
    p.remark = js(row, "remark");
    p.hashed = BcryptUtil::hashPassword(pwd);
    prepared.push_back(std::move(p));
  }

  // 第二阶段：单事务内多行 INSERT（整批原子）。导入不挂部门（dept_dept_id=NULL）——导入列锁定
  // 为 userName/nickName/phonenumber/password/status，控制器层表头校验已挡掉 deptId 等非导入列
  // 超 1000 分片防超 max_allowed_packet；事务在 trans 析构时提交，任一分片抛异常则整批回滚
  constexpr size_t kChunk = 1000;
  auto trans = DbUtil::db()->newTransaction();
  for (size_t base = 0; base < prepared.size(); base += kChunk) {
    size_t end = std::min(base + kChunk, prepared.size());
    std::string sql =
        "INSERT INTO sys_user (user_name, nick_name, user_type, email, phonenumber, sex, avatar, password, salt, "
        "status, del_flag, login_ip, allow_multi_session, dept_dept_id, tenant_id, create_by, update_by, "
        "create_time, update_time, remark) VALUES ";
    for (size_t i = base; i < end; ++i) {
      const auto& p = prepared[i];
      // email/phonenumber 空串 → NULL（对齐 NULLIF 语义）
      std::string emailCol = p.email.empty() ? "NULL" : DbUtil::quote(p.email);
      std::string phoneCol = p.phonenumber.empty() ? "NULL" : DbUtil::quote(p.phonenumber);
      sql += (i > base ? ", " : "") + std::string("(") + DbUtil::quote(p.userName) + ", " +
             DbUtil::quote(p.nickName) + ", '00', " + emailCol + ", " + phoneCol + ", " + DbUtil::quote(p.sex) +
             ", '', " + DbUtil::quote(p.hashed) + ", '', " + DbUtil::quote(p.status) + ", '0', '', 0, NULL, " +
             std::to_string(tenantId) + ", " + DbUtil::quote(userName) + ", " + DbUtil::quote(userName) + ", " +
             DbUtil::quote(now) + ", " + DbUtil::quote(now) + ", " + DbUtil::quote(p.remark) + ")";
    }
    trans->execSqlSync(sql);
  }
}

void UserService::updateUser(const drogon::HttpRequestPtr& req, const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long userId = ji(body, "userId", 0);
  assertNotSuperAdminUser(userId);
  // 存在性 + 租户校验
  Result exist = DbUtil::db()->execSqlSync(
      "SELECT 1 FROM sys_user WHERE user_id = ? AND del_flag = '0'" + DbUtil::tenantAnd("sys_user", req), userId);
  if (exist.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 用户不存在或不属当前租户
  if (!js(body, "userName").empty() && existsByUserName(req, js(body, "userName"), userId))
    throw ApiException(I18n::t("common.fail", lang), 500);  // 用户名已被占用
  auto roleIds = jarr(body, "roleIds");
  auto postIds = jarr(body, "postIds");
  assertNoSuperAdminRole(roleIds);

  long deptId = ji(body, "deptId", 0);
  std::string deptCol = deptId ? std::to_string(deptId) : "NULL";
  DbUtil::db()->execSqlSync(
      "UPDATE sys_user SET nick_name=?, email=NULLIF(?, ''), phonenumber=NULLIF(?, ''), sex=?, status=?, "
      "dept_dept_id=" +
          deptCol + ", remark=?, update_by=?, update_time=? WHERE user_id=" + std::to_string(userId),
      js(body, "nickName"), js(body, "email"), js(body, "phonenumber"), js(body, "sex", "0"), js(body, "status", "0"),
      js(body, "remark"), userName, DbUtil::utcNow());
  writeRolesPosts(userId, roleIds, postIds);
  // 角色/部门/状态可能变，失效登录态强制重登
  SessionCache::clearUser(userId);
}

void UserService::remove(const drogon::HttpRequestPtr& req, const std::vector<long>& userIds,
                         const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  if (userIds.empty()) return;
  for (long id : userIds)
    if (id == kSuperAdminUserId) throw ApiException(I18n::t("common.forbidden", lang), 500);  // 超管不可删
  DbUtil::db()->execSqlSync(
      "UPDATE sys_user SET del_flag = '2', update_by = " + DbUtil::quote(userName) + ", update_time = " +
          DbUtil::quote(DbUtil::utcNow()) + " WHERE user_id IN (" + DbUtil::joinIds(userIds) + ")" +
          DbUtil::tenantAnd("sys_user", req));
  SessionCache::clearUsers(userIds);
}

void UserService::resetPwd(const drogon::HttpRequestPtr& req, long userId, const std::string& password,
                           const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  assertNotSuperAdminUser(userId);
  Result exist = DbUtil::db()->execSqlSync(
      "SELECT 1 FROM sys_user WHERE user_id = ? AND del_flag = '0'" + DbUtil::tenantAnd("sys_user", req), userId);
  if (exist.empty()) throw ApiException(I18n::t("common.fail", lang), 500);
  std::string hashed = BcryptUtil::hashPassword(password);
  DbUtil::db()->execSqlSync("UPDATE sys_user SET password = ?, salt = '', update_by = ?, update_time = ? WHERE "
                            "user_id = ?",
                            hashed, userName, DbUtil::utcNow(), userId);
  SessionCache::clearUser(userId);
}

void UserService::updateProfile(const drogon::HttpRequestPtr& req, const Json::Value& body, long userId) {
  // 个人中心：只更新 body 中出现的 biz 字段（nick_name/phonenumber/email/sex/avatar），不动角色岗位/状态/部门
  // 对齐 NestJS updataProfile：set({...reqUpdataSelfDto, updateTime})，DTO 字段未传则不更新
  // 字符串值走 quote 内联（中和注入，对齐 DbUtil 约定）；可空列用 NULLIF(val, '')
  std::vector<std::string> sets;
  if (body.isMember("nickName") && !body["nickName"].isNull())
    sets.push_back("nick_name = " + DbUtil::quote(body["nickName"].asString()));
  if (body.isMember("phonenumber") && !body["phonenumber"].isNull())
    sets.push_back("phonenumber = NULLIF(" + DbUtil::quote(body["phonenumber"].asString()) + ", '')");
  if (body.isMember("email") && !body["email"].isNull())
    sets.push_back("email = NULLIF(" + DbUtil::quote(body["email"].asString()) + ", '')");
  if (body.isMember("sex") && !body["sex"].isNull())
    sets.push_back("sex = " + DbUtil::quote(body["sex"].asString()));
  if (body.isMember("avatar") && !body["avatar"].isNull())
    sets.push_back("avatar = " + DbUtil::quote(body["avatar"].asString()));
  if (sets.empty()) return;  // 无可更新字段直接返回（对齐 set 空对象的 no-op）

  std::string sql = "UPDATE sys_user SET ";
  for (size_t i = 0; i < sets.size(); ++i) sql += (i ? ", " : "") + sets[i];
  sql += ", update_time = " + DbUtil::quote(DbUtil::utcNow()) + " WHERE user_id = " + std::to_string(userId) +
         DbUtil::tenantAnd("sys_user", req);
  DbUtil::db()->execSqlSync(sql);
}

void UserService::updateSelfPwd(const drogon::HttpRequestPtr& req, const std::string& oldPassword,
                                const std::string& newPassword, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  // 按当前登录用户名查用户（含 password），对齐 NestJS findOneByUsername
  Result r = DbUtil::db()->execSqlSync(
      "SELECT user_id, password FROM sys_user WHERE user_name = ? AND del_flag = '0'" +
          DbUtil::tenantAnd("sys_user", req),
      userName);
  if (r.empty()) throw ApiException(I18n::t("common.fail", lang), 500);
  const Row& row = r[0];
  long userId = row["user_id"].as<long>();
  std::string hash = row["password"].isNull() ? "" : row["password"].as<std::string>();
  // 校验旧密码（对齐 NestJS bcrypt.compareSync，错则抛"旧密码错误"）
  if (!BcryptUtil::verify(oldPassword, hash)) throw ApiException("旧密码错误", 500);
  std::string hashed = BcryptUtil::hashPassword(newPassword);
  DbUtil::db()->execSqlSync("UPDATE sys_user SET password = ?, salt = '', update_time = ? WHERE user_id = ?", hashed,
                            DbUtil::utcNow(), userId);
  // version key 存在则置 2 强制重登（对齐 NestJS：if get(version) → set(version, 2)）
  if (RedisUtil::exists(RedisKeys::adminVersion(userId)))
    RedisUtil::set(RedisKeys::adminVersion(userId), "2");
}

void UserService::updateAuthRole(const drogon::HttpRequestPtr& req, long userId, const std::vector<long>& roleIds,
                                 const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  assertNotSuperAdminUser(userId);
  assertNoSuperAdminRole(roleIds);
  Result exist = DbUtil::db()->execSqlSync(
      "SELECT 1 FROM sys_user WHERE user_id = ? AND del_flag = '0'" + DbUtil::tenantAnd("sys_user", req), userId);
  if (exist.empty()) throw ApiException(I18n::t("common.fail", lang), 500);
  auto db = DbUtil::db();
  db->execSqlSync("UPDATE sys_user SET update_by = ?, update_time = ? WHERE user_id = ?", userName, DbUtil::utcNow(),
                  userId);
  db->execSqlSync("DELETE FROM sys_user_role WHERE user_id = ?", userId);
  if (!roleIds.empty()) {
    std::string sql = "INSERT INTO sys_user_role (user_id, role_id) VALUES ";
    for (size_t i = 0; i < roleIds.size(); ++i)
      sql += (i ? "," : "") + std::string("(") + std::to_string(userId) + "," + std::to_string(roleIds[i]) + ")";
    db->execSqlSync(sql);
  }
  SessionCache::clearUser(userId);
}

void UserService::changeStatus(const drogon::HttpRequestPtr& req, long userId, const std::string& status,
                               const std::string& userName) {
  assertNotSuperAdminUser(userId);
  DbUtil::db()->execSqlSync(
      "UPDATE sys_user SET status = ?, update_by = ?, update_time = ? WHERE user_id = ?" +
          DbUtil::tenantAnd("sys_user", req),
      status, userName, DbUtil::utcNow(), userId);
  SessionCache::clearUser(userId);
}

Json::Value UserService::authRole(const drogon::HttpRequestPtr& req, long userId) {
  Json::Value user = userAllInfo(req, userId);
  Json::Value allRoles = listAllRoles(req);
  // 标记用户是否拥有各角色
  std::set<long> assigned;
  if (user.isObject() && user.isMember("roles"))
    for (const auto& r : user["roles"]) assigned.insert(r["roleId"].asInt64());
  Json::Value roles(Json::arrayValue);
  for (auto role : allRoles) {
    role["flag"] = assigned.count(role["roleId"].asInt64()) > 0;
    roles.append(role);
  }
  Json::Value data(Json::objectValue);
  data["roles"] = roles;
  data["user"] = user;
  return data;
}
