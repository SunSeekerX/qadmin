#include "modules/login/AuthService.h"

#include <drogon/drogon.h>

#include <algorithm>
#include <chrono>
#include <set>

#include "common/BcryptUtil.h"
#include "common/Common.h"
#include "common/Env.h"
#include "common/I18nCatalog.h"
#include "common/RedisKeys.h"
#include "common/RedisUtil.h"
#include "modules/login/RouterTree.h"
#include "modules/monitor/LogService.h"
#include "modules/system/TenantService.h"

using drogon::orm::DbClientPtr;
using drogon::orm::Result;
using drogon::orm::Row;

namespace {

DbClientPtr db() { return drogon::app().getDbClient(); }

// 当前 UTC datetime 字符串（DB 始终存 UTC）
std::string utcNow() {
  auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
#if defined(_WIN32)
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char buf[20];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
  return buf;
}

// sessionId = uuid 去横线取前 12 位（对齐 NestJS）
std::string newSessionId() {
  std::string u = drogon::utils::getUuid();  // 形如 8-4-4-4-12
  std::string s;
  for (char c : u)
    if (c != '-') s.push_back(c);
  return s.substr(0, 12);
}

}  // namespace

bool AuthService::checkCaptchaRequired(const std::string& ip) {
  auto v = RedisUtil::get(RedisKeys::loginAttempts(ip));
  if (!v) return false;
  try {
    return std::stoi(*v) >= 3;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return false;
  }
}

void AuthService::incrementLoginAttempts(const std::string& ip) {
  auto key = RedisKeys::loginAttempts(ip);
  RedisUtil::incr(key);
  RedisUtil::expire(key, RedisKeys::kLoginAttemptsTtl);
}

void AuthService::resetLoginAttempts(const std::string& ip) { RedisUtil::del(RedisKeys::loginAttempts(ip)); }

int AuthService::initOrGetVersion(long userId) { return RedisUtil::initVersion(RedisKeys::adminVersion(userId)); }

std::optional<UserRow> AuthService::findUserByName(const std::string& userName, int tenantId) {
  // 对齐 NestJS findOneByUsername：del_flag='0' status='0' + 租户过滤
  std::string sql =
      "SELECT user_id, user_name, nick_name, password, status, del_flag, dept_dept_id, tenant_id, "
      "allow_multi_session FROM sys_user WHERE user_name = ? AND del_flag = '0' AND status = '0'";
  Result r = Env::get().tenantEnable ? db()->execSqlSync(sql + " AND tenant_id = ?", userName, tenantId)
                                     : db()->execSqlSync(sql, userName);
  if (r.empty()) return std::nullopt;
  const Row& row = r[0];
  UserRow u;
  u.userId = row["user_id"].as<long>();
  u.userName = row["user_name"].as<std::string>();
  u.nickName = row["nick_name"].as<std::string>();
  u.password = row["password"].as<std::string>();
  u.status = row["status"].as<std::string>();
  u.delFlag = row["del_flag"].as<std::string>();
  if (!row["dept_dept_id"].isNull()) u.deptId = row["dept_dept_id"].as<long>();
  u.tenantId = row["tenant_id"].as<int>();
  u.allowMultiSession = row["allow_multi_session"].as<int>();
  return u;
}

std::optional<UserRow> AuthService::findUserById(long userId) {
  // getInfo/getRouters：按 userId 全局读本人（忽略租户），仍过滤 del_flag/status
  Result r = db()->execSqlSync(
      "SELECT user_id, user_name, nick_name, password, status, del_flag, dept_dept_id, tenant_id, "
      "allow_multi_session FROM sys_user WHERE user_id = ? AND del_flag = '0' AND status = '0'",
      userId);
  if (r.empty()) return std::nullopt;
  const Row& row = r[0];
  UserRow u;
  u.userId = row["user_id"].as<long>();
  u.userName = row["user_name"].as<std::string>();
  u.nickName = row["nick_name"].as<std::string>();
  u.password = row["password"].as<std::string>();
  u.status = row["status"].as<std::string>();
  u.delFlag = row["del_flag"].as<std::string>();
  if (!row["dept_dept_id"].isNull()) u.deptId = row["dept_dept_id"].as<long>();
  u.tenantId = row["tenant_id"].as<int>();
  u.allowMultiSession = row["allow_multi_session"].as<int>();
  return u;
}

std::vector<std::string> AuthService::loadRoleKeys(long userId) {
  Result r = db()->execSqlSync(
      "SELECT r.role_key FROM sys_role r INNER JOIN sys_user_role ur ON ur.role_id = r.role_id "
      "WHERE ur.user_id = ? AND r.del_flag = '0' AND r.status = '0'",
      userId);
  std::vector<std::string> keys;
  for (const auto& row : r) keys.push_back(row["role_key"].as<std::string>());
  return keys;
}

std::vector<long> AuthService::loadRoleIds(long userId) {
  Result r = db()->execSqlSync(
      "SELECT r.role_id FROM sys_role r INNER JOIN sys_user_role ur ON ur.role_id = r.role_id "
      "WHERE ur.user_id = ? AND r.del_flag = '0' AND r.status = '0'",
      userId);
  std::vector<long> ids;
  for (const auto& row : r) ids.push_back(row["role_id"].as<long>());
  return ids;
}

// 完整角色对象数组（对齐 NestJS getInfo 缓存 user.roles 全字段，camelCase）
Json::Value AuthService::loadRoleObjects(long userId) {
  Result r = db()->execSqlSync(
      "SELECT r.role_id, r.role_name, r.role_key, r.role_sort, r.data_scope, r.menu_check_strictly, "
      "r.dept_check_strictly, r.status, r.del_flag, r.tenant_id, r.create_time, r.update_time, "
      "r.create_by, r.update_by, r.remark "
      "FROM sys_role r INNER JOIN sys_user_role ur ON ur.role_id = r.role_id "
      "WHERE ur.user_id = ? AND r.del_flag = '0' AND r.status = '0'",
      userId);
  Json::Value arr(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value role(Json::objectValue);
    role["roleId"] = row["role_id"].as<long>();
    role["roleName"] = row["role_name"].as<std::string>();
    role["roleKey"] = row["role_key"].as<std::string>();
    role["roleSort"] = row["role_sort"].as<int>();
    role["dataScope"] = row["data_scope"].as<std::string>();
    role["menuCheckStrictly"] = row["menu_check_strictly"].as<int>() != 0;
    role["deptCheckStrictly"] = row["dept_check_strictly"].as<int>() != 0;
    role["status"] = row["status"].as<std::string>();
    role["delFlag"] = row["del_flag"].as<std::string>();
    role["tenantId"] = row["tenant_id"].as<int>();
    role["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
    role["updateTime"] = row["update_time"].isNull() ? "" : row["update_time"].as<std::string>();
    role["createBy"] = row["create_by"].as<std::string>();
    role["updateBy"] = row["update_by"].as<std::string>();
    role["remark"] = row["remark"].as<std::string>();
    arr.append(role);
  }
  return arr;
}

std::vector<std::string> AuthService::permissionsByRoles(const std::vector<long>& roleIds) {
  if (roleIds.empty()) return {};
  // 对齐 NestJS getAllPermissionsByRoles：role.status=0 del_flag=0，perms 非空，去重
  std::string inClause;
  for (size_t i = 0; i < roleIds.size(); ++i) inClause += (i ? "," : "") + std::to_string(roleIds[i]);
  Result r = db()->execSqlSync(
      "SELECT DISTINCT m.perms FROM sys_menu m "
      "INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id "
      "INNER JOIN sys_role r ON r.role_id = rm.role_id AND r.del_flag = '0' "
      "WHERE m.perms IS NOT NULL AND m.perms != '' AND r.status = '0' AND r.role_id IN (" + inClause + ")");
  std::vector<std::string> perms;
  for (const auto& row : r) perms.push_back(row["perms"].as<std::string>());
  return perms;
}

std::string AuthService::deptName(long deptId) {
  Result r = db()->execSqlSync("SELECT dept_name FROM sys_dept WHERE dept_id = ?", deptId);
  if (r.empty()) return "";
  return r[0]["dept_name"].as<std::string>();
}

UserRow AuthService::validateLogin(const drogon::HttpRequestPtr& req, const std::string& username,
                                   const std::string& password, const std::string& uuid,
                                   const std::string& code, const std::string& lang) {
  std::string ip = Common::reqIp(req);
  int tenantId = 0;
  if (Env::get().tenantEnable) {
    std::string th = req->getHeader("tenant-id");
    if (th.empty()) throw I18n::bizError("TENANT_MISSING", lang);
    try {
      tenantId = std::stoi(th);
    } catch (const std::exception& e) {
      std::cerr << e.what() << '\n';
      throw I18n::bizError("TENANT_MISSING", lang);
    }
    // 租户存在性/停用/过期校验（对齐 NestJS LocalStrategy → TenantService.validTenant）
    TenantService().validTenant(tenantId, lang);
  }

  // 验证码门控：同 IP 失败≥3 才校验验证码
  if (checkCaptchaRequired(ip)) {
    auto stored = RedisUtil::get(RedisKeys::captcha(uuid));
    std::string lc = code, ls = stored ? *stored : "";
    std::transform(lc.begin(), lc.end(), lc.begin(), ::tolower);
    std::transform(ls.begin(), ls.end(), ls.begin(), ::tolower);
    if (!stored || lc != ls) throw I18n::bizError("CAPTCHA_ERROR", lang);
    RedisUtil::del(RedisKeys::captcha(uuid));
  }

  // 校验账号密码；失败累加计数，成功清零
  try {
    auto user = findUserByName(username, tenantId);
    if (!user) throw I18n::bizError("USER_PASSWORD_ERROR", lang);
    if (!BcryptUtil::verify(password, user->password)) throw I18n::bizError("USER_PASSWORD_ERROR", lang);
    resetLoginAttempts(ip);
    return *user;
  } catch (...) {
    incrementLoginAttempts(ip);
    throw;
  }
}

Json::Value AuthService::issueToken(const drogon::HttpRequestPtr& req, const UserRow& user) {
  std::string ip = Common::reqIp(req);
  resetLoginAttempts(ip);

  std::string sessionId = newSessionId();
  // 恒按用户真实 tenant_id 签发（对齐 C#/NestJS），与中间件每请求回源闭环
  int tenantId = user.tenantId;

  int version = initOrGetVersion(user.userId);
  std::string token = JwtUtil::generate(user.userId, version, sessionId, tenantId);
  int ttl = Env::get().tokenPeriod;

  if (user.allowMultiSession == 1) {
    // 多会话：Set 存多 token，清旧单会话残留
    RedisUtil::del(RedisKeys::adminOnline(user.userId));
    RedisUtil::del(RedisKeys::adminToken(user.userId));
    RedisUtil::sadd(RedisKeys::adminTokens(user.userId), token);
    RedisUtil::expire(RedisKeys::adminTokens(user.userId), ttl);
  } else {
    // 单会话：覆盖旧 token
    RedisUtil::del(RedisKeys::adminOnline(user.userId));
    RedisUtil::setEx(RedisKeys::adminToken(user.userId), token, ttl);
  }

  // 写在线 session 记录（AdminOnlineFields 子集，对齐 C# WriteLoginLogAndOnline）
  Json::Value online(Json::objectValue);
  online["userName"] = user.userName;
  online["ipaddr"] = ip;
  online["loginLocation"] = "";
  online["browser"] = "";
  online["os"] = "";
  online["status"] = "0";
  online["msg"] = "登录成功";
  online["loginTime"] = utcNow();
  std::string onlineKey = RedisKeys::adminOnlineSession(user.userId, sessionId);
  online["tokenId"] = onlineKey;
  online["deptName"] = user.deptId ? deptName(*user.deptId) : "";
  online["sessionId"] = sessionId;
  online["jwtToken"] = token;
  Json::FastWriter writer;
  std::string onlineJson = writer.write(online);
  if (!onlineJson.empty() && onlineJson.back() == '\n') onlineJson.pop_back();
  RedisUtil::setEx(onlineKey, onlineJson, ttl);

  // 回填权限缓存
  getInfo(user.userId);

  // 写登录日志（对齐 NestJS addLogininfor，成功记录；非关键补充记录，内部已 try 吞异常）
  LogService().addLogininfor(user.userName, ip, req->getHeader("user-agent"), "0", "登录成功");

  Json::Value result(Json::objectValue);
  result["token"] = token;
  return result;
}

// 社交登录签发：按 userId 全局加载（忽略租户），复核 del/status，按用户真实租户签发
// 对齐 NestJS issueTokenForSocial（issueToken 内部已恒按 user.tenantId 签发）
Json::Value AuthService::issueTokenForUserId(const drogon::HttpRequestPtr& req, long userId) {
  const std::string lang = Env::get().i18nDefaultLang;
  auto user = findUserById(userId);  // del_flag='0' status='0' 已过滤
  if (!user) throw I18n::bizError("USER_NOT_EXIST", lang);
  return issueToken(req, *user);
}

Json::Value AuthService::getInfo(long userId) {
  const std::string lang = Env::get().i18nDefaultLang;
  auto user = findUserById(userId);
  if (!user) throw I18n::bizError("USER_INFO_CHANGED", lang);

  auto roleKeys = loadRoleKeys(userId);
  auto roleIds = loadRoleIds(userId);
  bool isAdmin = std::find(roleKeys.begin(), roleKeys.end(), "admin") != roleKeys.end();

  std::vector<std::string> permissions;
  if (roleKeys.empty())
    permissions = {};
  else if (isAdmin)
    permissions = {"*:*:*"};
  else
    permissions = permissionsByRoles(roleIds);

  std::string dName = user->deptId ? deptName(*user->deptId) : "";
  std::string deptIdStr = user->deptId ? std::to_string(*user->deptId) : "";

  // 序列化数组
  Json::FastWriter writer;
  auto toJsonArr = [](const std::vector<std::string>& v) {
    Json::Value arr(Json::arrayValue);
    for (const auto& s : v) arr.append(s);
    return arr;
  };
  Json::Value permsArr = toJsonArr(permissions);
  Json::Value roleKeysArr = toJsonArr(roleKeys);

  auto trim = [](std::string s) {
    if (!s.empty() && s.back() == '\n') s.pop_back();
    return s;
  };

  int ttl = Env::get().tokenPeriod;
  RedisUtil::setEx(RedisKeys::adminName(userId), user->userName, ttl);
  RedisUtil::setEx(RedisKeys::adminNickName(userId), user->nickName, ttl);
  RedisUtil::setEx(RedisKeys::adminDeptId(userId), deptIdStr, ttl);
  RedisUtil::setEx(RedisKeys::adminDeptName(userId), dName, ttl);
  RedisUtil::setEx(RedisKeys::adminPermissions(userId), trim(writer.write(permsArr)), ttl);
  RedisUtil::setEx(RedisKeys::adminRoleKeys(userId), trim(writer.write(roleKeysArr)), ttl);
  // roles 对象列表：缓存完整角色对象数组 JSON（对齐 NestJS p.set(roles, JSON.stringify(user.roles))）
  RedisUtil::setEx(RedisKeys::adminRoles(userId), trim(writer.write(loadRoleObjects(userId))), ttl);

  Json::Value userVo(Json::objectValue);
  userVo["userId"] = static_cast<Json::Int64>(user->userId);
  userVo["userName"] = user->userName;
  userVo["nickName"] = user->nickName;
  userVo["deptId"] = deptIdStr;
  Json::Value result(Json::objectValue);
  result["user"] = userVo;
  result["roles"] = roleKeysArr;
  result["permissions"] = permsArr;
  return result;
}

Json::Value AuthService::getRouters(long userId) {
  auto user = findUserById(userId);
  if (!user) return Json::Value(Json::arrayValue);
  auto roleKeys = loadRoleKeys(userId);
  auto roleIds = loadRoleIds(userId);
  bool isAdmin = std::find(roleKeys.begin(), roleKeys.end(), "admin") != roleKeys.end();
  if (!isAdmin && roleIds.empty()) return Json::Value(Json::arrayValue);

  // 查菜单（M/C 且 status=0；非 admin 按角色过滤）。停用祖先裁剪略，见已知缺口
  std::string sql =
      "SELECT m.menu_id, IFNULL(m.parent_menu_id,0) AS parent_id, m.menu_name, m.order_num, m.path, "
      "m.component, m.query, m.is_frame, m.menu_type, m.visible, m.status, m.perms, m.icon, m.is_cache "
      "FROM sys_menu m ";
  if (!isAdmin) {
    std::string inClause;
    for (size_t i = 0; i < roleIds.size(); ++i) inClause += (i ? "," : "") + std::to_string(roleIds[i]);
    sql +=
        "INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id "
        "INNER JOIN sys_role r ON r.role_id = rm.role_id AND r.del_flag = '0' AND r.status = '0' "
        "WHERE m.menu_type IN ('M','C') AND m.status = '0' AND r.role_id IN (" + inClause +
        ") GROUP BY m.menu_id ORDER BY m.order_num";
  } else {
    sql += "WHERE m.menu_type IN ('M','C') AND m.status = '0' ORDER BY m.order_num";
  }
  Result r = db()->execSqlSync(sql);
  std::vector<MenuRow> menus;
  for (const auto& row : r) {
    MenuRow m;
    m.menuId = row["menu_id"].as<long>();
    m.parentId = row["parent_id"].as<long>();
    m.menuName = row["menu_name"].as<std::string>();
    m.orderNum = row["order_num"].as<int>();
    m.path = row["path"].isNull() ? "" : row["path"].as<std::string>();
    if (!row["component"].isNull()) m.component = row["component"].as<std::string>();
    if (!row["query"].isNull()) m.query = row["query"].as<std::string>();
    m.isFrame = row["is_frame"].as<int>();
    m.menuType = row["menu_type"].as<std::string>();
    m.visible = row["visible"].as<std::string>();
    m.status = row["status"].as<std::string>();
    if (!row["perms"].isNull()) m.perms = row["perms"].as<std::string>();
    m.icon = row["icon"].isNull() ? "" : row["icon"].as<std::string>();
    m.isCache = row["is_cache"].as<std::string>();
    menus.push_back(m);
  }
  return RouterTree::build(menus);
}

void AuthService::logout(const std::string& token) {
  auto claims = JwtUtil::parseNoExpiry(token);
  if (!claims) return;
  long userId = claims->userId;
  // 先尝试 Set 移除（多会话），未命中再删单 token 键
  long removed = RedisUtil::srem(RedisKeys::adminTokens(userId), token);
  if (removed == 0) {
    auto single = RedisUtil::get(RedisKeys::adminToken(userId));
    if (single && *single == token) RedisUtil::del(RedisKeys::adminToken(userId));
  }
  if (!claims->sid.empty()) RedisUtil::del(RedisKeys::adminOnlineSession(userId, claims->sid));
  RedisUtil::del(RedisKeys::adminOnline(userId));
}
