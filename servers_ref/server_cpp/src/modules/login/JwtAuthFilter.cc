#include "modules/login/JwtAuthFilter.h"

#include <drogon/drogon.h>
#include <algorithm>
#include <ctime>

#include "common/Common.h"
#include "common/Env.h"
#include "common/I18nCatalog.h"
#include "common/JwtUtil.h"
#include "common/RedisKeys.h"
#include "common/RedisUtil.h"
#include "modules/login/SessionCache.h"
#include "modules/system/TenantService.h"

using namespace drogon;

void JwtAuthFilter::doFilter(const HttpRequestPtr& req, FilterCallback&& fcb, FilterChainCallback&& fccb) {
  std::string lang = Common::reqLang(req);
  auto reject = [&](const std::string& bizCode) {
    fcb(Common::fail(I18n::bizError(bizCode, lang)));
  };

  std::string auth = req->getHeader("authorization");
  if (auth.size() < 7 || auth.compare(0, 7, "Bearer ") != 0) {
    reject("SESSION_EXPIRED");
    return;
  }
  std::string token = auth.substr(7);

  auto claims = JwtUtil::verify(token);
  if (!claims) {
    reject("SESSION_EXPIRED");
    return;
  }
  long userId = claims->userId;

  // 新多设备凭据独立过期，只有不带 idle 的存量会话可以走 Set。
  auto key = RedisKeys::adminToken(userId);
  auto single = RedisUtil::get(key);
  bool present = single && *single == token;
  if (!present && claims->idle > 0) {
    key = RedisKeys::adminSessionToken(userId, claims->sid);
    auto device = RedisUtil::get(key);
    present = device && *device == token;
  } else if (!present) {
    key = RedisKeys::adminTokens(userId);
    present = RedisUtil::sismember(key, token);
  }
  if (!present) {
    reject("SESSION_EXPIRED");
    return;
  }

  // 密码版本号
  auto ver = RedisUtil::get(RedisKeys::adminVersion(userId));
  if (!ver) {
    reject("USER_INFO_CHANGED");
    return;
  }
  int pv = 0;
  try {
    pv = std::stoi(*ver);
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    reject("USER_INFO_CHANGED");
    return;
  }
  if (pv != claims->pv) {
    reject("USER_INFO_CHANGED");
    return;
  }

  // DB 回源复核（对齐 NestJS validateToken）：del_flag/status/tenant
  try {
    auto r = app().getDbClient()->execSqlSync(
        "SELECT del_flag, status, tenant_id FROM sys_user WHERE user_id = ?", userId);
    if (r.empty() || r[0]["del_flag"].as<std::string>() != "0") {
      reject("USER_NOT_EXIST");
      return;
    }
    if (r[0]["status"].as<std::string>() != "0") {
      reject("USER_DISABLED");
      return;
    }
    if (Env::get().tenantEnable && r[0]["tenant_id"].as<int>() != claims->tenantId) {
      reject("TENANT_CHANGED");
      return;
    }
  } catch (const std::exception& e) {
    std::cerr << "[jwt-filter] db recheck failed: " << e.what() << '\n';
    reject("SESSION_EXPIRED");
    return;
  }

  // 租户安全（对齐 NestJS TenantSecurityGuard）：读 tenant-id header 与 JWT 租户比对。
  // - 超管(jwtTenant=0)：header 缺省落系统租户 0；header 指定非 0 租户须校验其合法(存在/未停用/未过期)，否则 403
  // - 普通租户：header 缺省用 JWT 回填；header 与 JWT 不一致 → 403 越权；一致则校验该租户合法
  // 生效租户注入 attributes 供 controller/tenantAnd 使用（超管带 header 时以 header 目标租户为上下文）
  long effectiveTenantId = claims->tenantId;
  if (Env::get().tenantEnable) {
    std::string th = req->getHeader("tenant-id");
    bool headerPresent = !th.empty();
    long headerTenantId = 0;
    if (headerPresent) {
      try {
        headerTenantId = std::stol(th);
      } catch (const std::exception&) {
        reject("FORBIDDEN");
        return;
      }
    }
    try {
      if (claims->tenantId == 0) {
        if (headerPresent && headerTenantId != 0) {
          TenantService().validTenant(headerTenantId, lang);
          effectiveTenantId = headerTenantId;
        }
      } else {
        if (headerPresent && headerTenantId != claims->tenantId) {
          reject("FORBIDDEN");
          return;
        }
        TenantService().validTenant(claims->tenantId, lang);
      }
    } catch (const ApiException& e) {
      fcb(Common::fail(e));
      return;
    }
  }

  // worker SSE 重用同一请求，每帧仍验权，只按窗口节拍检查续期。
  const long now = static_cast<long>(std::time(nullptr));
  if (now >= claims->exp) {
    reject("SESSION_EXPIRED");
    return;
  }
  if (now >= req->attributes()->get<long>("nextSessionTouch")) {
    long ttl = claims->idle > 0
        ? SessionCache::slide(userId, claims->sid, key, token, pv, claims->idle, claims->exp - now)
        : RedisUtil::ttl(key);
    if (ttl == -2) {
      reject("SESSION_EXPIRED");
      return;
    }
    long interval = claims->idle > 0 ? std::clamp(claims->idle / 3, 15L, 900L) : 900L;
    req->attributes()->insert("nextSessionTouch", now + interval);
    req->attributes()->insert("idleExpireAt", ttl < 0 || ttl >= claims->exp - now ? claims->exp : now + ttl);
    req->attributes()->insert("maxExpireAt", claims->exp);
  }
  // 注入上下文供 controller 读取
  req->attributes()->insert("userId", userId);
  req->attributes()->insert("tenantId", static_cast<int>(effectiveTenantId));
  fccb();
}
