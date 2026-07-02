// RBAC 鉴权辅助实现：权限串守卫 + dataScope WHERE 构建 + 缓存失效
#include "common/authz.h"
#include "common/redis.h"
#include "common/redis_keys.h"

#include <cjson/cJSON.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// 别名白名单：^[a-z][a-z0-9_]*$（对齐 NestJS aliasPattern，防 SQL 注入）
static int alias_valid(const char *s) {
  if (!s || !s[0]) return 0;
  if (!isalpha((unsigned char)s[0])) return 0;
  for (int i = 0; s[i]; i++) {
    char c = s[i];
    if (!(isalnum((unsigned char)c) || c == '_')) return 0;
  }
  return 1;
}

// 解析权限缓存为字符串数组 cJSON；调用方 cJSON_Delete。缺失返回 NULL
static cJSON *load_permissions(long user_id) {
  char keybuf[128];
  char *raw = redis_get(rk_admin_permissions(keybuf, sizeof(keybuf), user_id));
  if (!raw) return NULL;
  cJSON *arr = cJSON_Parse(raw);
  free(raw);
  return arr;
}

// 集合是否含某串
static int set_has(cJSON *arr, const char *needle) {
  if (!arr) return 0;
  cJSON *item = NULL;
  cJSON_ArrayForEach(item, arr) {
    if (cJSON_IsString(item) && strcmp(item->valuestring, needle) == 0) return 1;
  }
  return 0;
}

const char *authz_require(http_ctx_t *ctx, const char *const *perms, int perm_count, authz_logical_t logical) {
  long user_id = ctx->auth_user_id;
  cJSON *perm_set = load_permissions(user_id);
  if (!perm_set) return "SESSION_EXPIRED"; // 缓存缺失 → 会话过期(401)

  // god-mode：权限含 '*:*:*' 放行（对齐 guard isSuper）
  if (set_has(perm_set, "*:*:*")) {
    cJSON_Delete(perm_set);
    return NULL;
  }

  int ok;
  if (logical == AUTHZ_AND) {
    ok = 1;
    for (int i = 0; i < perm_count; i++) {
      if (!set_has(perm_set, perms[i])) { ok = 0; break; }
    }
  } else {
    ok = 0;
    for (int i = 0; i < perm_count; i++) {
      if (set_has(perm_set, perms[i])) { ok = 1; break; }
    }
  }
  cJSON_Delete(perm_set);
  return ok ? NULL : "FORBIDDEN"; // 权限不足(403)
}

const char *authz_require_admin_role(http_ctx_t *ctx) {
  char keybuf[128];
  char *roles_raw = redis_get(rk_admin_roles(keybuf, sizeof(keybuf), ctx->auth_user_id));
  if (!roles_raw) return "SESSION_EXPIRED"; // 缓存缺失 → 会话过期(401)
  cJSON *roles = cJSON_Parse(roles_raw);
  free(roles_raw);
  if (!roles) return "FORBIDDEN";
  const char *result = "FORBIDDEN";
  cJSON *role = NULL;
  cJSON_ArrayForEach(role, roles) {
    cJSON *rk = cJSON_GetObjectItem(role, "roleKey");
    if (cJSON_IsString(rk) && strcmp(rk->valuestring, "admin") == 0) { result = NULL; break; }
  }
  cJSON_Delete(roles);
  return result;
}

int authz_data_scope(http_ctx_t *ctx, const char *dept_alias, const char *user_alias, char *out, int out_size) {
  out[0] = '\0';
  if (!alias_valid(dept_alias) || !alias_valid(user_alias)) return 0; // 防注入

  long user_id = ctx->auth_user_id;
  char keybuf[128];

  // 角色对象数组 {roleId, roleKey, dataScope}（对齐 NestJS user.roles 缓存）
  char *roles_raw = redis_get(rk_admin_roles(keybuf, sizeof(keybuf), user_id));
  if (!roles_raw) return 0; // 缓存缺失
  cJSON *roles = cJSON_Parse(roles_raw);
  free(roles_raw);
  if (!roles) return 0;

  // admin 角色不过滤
  cJSON *role = NULL;
  cJSON_ArrayForEach(role, roles) {
    cJSON *rk = cJSON_GetObjectItem(role, "roleKey");
    if (cJSON_IsString(rk) && strcmp(rk->valuestring, "admin") == 0) {
      cJSON_Delete(roles);
      return 1; // out 空串 = 不过滤
    }
  }

  // 部门号（无部门 → 仅本人降级）
  char *dept_raw = redis_get(rk_admin_dept_id(keybuf, sizeof(keybuf), user_id));
  long dept_id = (dept_raw && dept_raw[0]) ? atol(dept_raw) : 0;
  int has_dept = (dept_raw && dept_raw[0]);
  if (dept_raw) free(dept_raw);

  // 拼 OR 片段（不含外层括号，前导 " OR " 后续统一去掉）
  char buf[2048];
  int off = 0;
  int all = 0;
  cJSON_ArrayForEach(role, roles) {
    cJSON *ds = cJSON_GetObjectItem(role, "dataScope");
    cJSON *rid = cJSON_GetObjectItem(role, "roleId");
    const char *scope = cJSON_IsString(ds) ? ds->valuestring : "";
    long role_id = cJSON_IsNumber(rid) ? (long)rid->valuedouble : 0;
    if (strcmp(scope, "1") == 0) { all = 1; break; } // 全部数据权限
    else if (strcmp(scope, "2") == 0) {
      int _n = snprintf(buf + off, sizeof(buf) - off,
        " OR %s.dept_id IN ( SELECT dept_id FROM sys_role_dept WHERE role_id = %ld )", dept_alias, role_id);
      if (_n > 0) { off += _n; if (off >= (int)sizeof(buf)) off = (int)sizeof(buf) - 1; }
    } else if (strcmp(scope, "3") == 0) {
      if (has_dept) {
        int _n = snprintf(buf + off, sizeof(buf) - off, " OR %s.dept_id = %ld", dept_alias, dept_id);
        if (_n > 0) { off += _n; if (off >= (int)sizeof(buf)) off = (int)sizeof(buf) - 1; }
      } else {
        int _n = snprintf(buf + off, sizeof(buf) - off, " OR %s.user_id = %ld", user_alias, user_id);
        if (_n > 0) { off += _n; if (off >= (int)sizeof(buf)) off = (int)sizeof(buf) - 1; }
      }
    } else if (strcmp(scope, "4") == 0) {
      if (has_dept) {
        int _n = snprintf(buf + off, sizeof(buf) - off,
          " OR %s.dept_id IN ( SELECT dept_id FROM sys_dept WHERE concat('.',mpath) like '%%.%ld.%%')", dept_alias, dept_id);
        if (_n > 0) { off += _n; if (off >= (int)sizeof(buf)) off = (int)sizeof(buf) - 1; }
      } else {
        int _n = snprintf(buf + off, sizeof(buf) - off, " OR %s.user_id = %ld", user_alias, user_id);
        if (_n > 0) { off += _n; if (off >= (int)sizeof(buf)) off = (int)sizeof(buf) - 1; }
      }
    } else if (strcmp(scope, "5") == 0) {
      int _n = snprintf(buf + off, sizeof(buf) - off, " OR %s.user_id = %ld", user_alias, user_id);
      if (_n > 0) { off += _n; if (off >= (int)sizeof(buf)) off = (int)sizeof(buf) - 1; }
    }
  }
  cJSON_Delete(roles);

  if (all) return 1; // 不过滤
  if (off > 0) {
    // 去掉前导 " OR "（4 字符），包外层括号
    snprintf(out, out_size, "(%s)", buf + 4);
  } else {
    // fail-closed：非 admin 无任何规则 → 仅本人
    snprintf(out, out_size, "(%s.user_id = %ld)", user_alias, user_id);
  }
  return 1;
}

char *authz_current_user_name(http_ctx_t *ctx, char *out, int out_size) {
  char keybuf[128];
  char *name = redis_get(rk_admin_name(keybuf, sizeof(keybuf), ctx->auth_user_id));
  if (name) {
    snprintf(out, out_size, "%s", name);
    free(name);
  } else {
    out[0] = '\0';
  }
  return out;
}

void authz_clear_user_session_cache(long user_id) {
  char keybuf[128];
  redis_del(rk_admin_token(keybuf, sizeof(keybuf), user_id));
  redis_del(rk_admin_tokens(keybuf, sizeof(keybuf), user_id));
  redis_del(rk_admin_permissions(keybuf, sizeof(keybuf), user_id));
  redis_del(rk_admin_role_keys(keybuf, sizeof(keybuf), user_id));
  redis_del(rk_admin_roles(keybuf, sizeof(keybuf), user_id));
  redis_del(rk_admin_dept_id(keybuf, sizeof(keybuf), user_id));
  redis_del(rk_admin_dept_name(keybuf, sizeof(keybuf), user_id));
  redis_del(rk_admin_name(keybuf, sizeof(keybuf), user_id));
  redis_del(rk_admin_nick_name(keybuf, sizeof(keybuf), user_id));
  // 在线态：删单键 online（session 粒度 SCAN 清理见 knownGaps，骨架与 login.c 一致只删单键）
  redis_del(rk_admin_online(keybuf, sizeof(keybuf), user_id));
  // 版本号存在(用户在线)才自增：使存量旧 pv 的 token 在 auth_guard 处失效
  char *ver = redis_get(rk_admin_version(keybuf, sizeof(keybuf), user_id));
  if (ver) {
    free(ver);
    redis_incr(rk_admin_version(keybuf, sizeof(keybuf), user_id));
  }
}
