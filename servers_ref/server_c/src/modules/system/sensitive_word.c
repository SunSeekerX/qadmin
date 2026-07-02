// sensitive_word 敏感词管理端点（CRUD + 文本检测）。逐字对齐 NestJS sys_sensitive_word.controller.ts + service.ts
// 所有端点鉴权：先跑 auth_guard 注入 ctx；CRUD 判权限串，test 仅需登录（对齐 NestJS test 无 @RequiresPermissions）
// L1 进程内 DFA(trie)：从启用词(status='0')构建，本进程写后即重建；多实例靠各自写或重启自愈（对齐 NestJS 注释，无 Pub/Sub）
// trie 跨连接线程共享，读/重建均持 g_trie_lock（MHD 线程每连接模型）
// 路由经 register_sensitive_word_routes 统一接入 router.c（签名对齐 register_notice_routes）
#include "handlers.h"
#include "common/authz.h"
#include "modules/system/db_sword.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// ========== UTF-8 码点工具（按码点迭代以对齐 JS for...of 语义）==========

// 返回起始于 s 的码点字节数（1..4）；非法/截断按 1 字节兜底
static int cp_len(const char *s) {
  unsigned char c = (unsigned char)s[0];
  if (c < 0x80) return 1;
  if ((c >> 5) == 0x6) return s[1] ? 2 : 1;
  if ((c >> 4) == 0xE) return (s[1] && s[2]) ? 3 : 1;
  if ((c >> 3) == 0x1E) return (s[1] && s[2] && s[3]) ? 4 : 1;
  return 1;
}

// 切分 text 为码点：offsets[i] 为第 i 个码点的字节起点，offsets[count] = 总字节数。调用方 free
static int *split_codepoints(const char *text, int *out_count) {
  int cap = 16, n = 0;
  int *offs = malloc(sizeof(int) * cap);
  int byte = 0;
  while (text[byte]) {
    if (n + 2 > cap) { cap *= 2; offs = realloc(offs, sizeof(int) * cap); }
    offs[n++] = byte;
    byte += cp_len(text + byte);
  }
  offs[n] = byte;
  *out_count = n;
  return offs;
}

// ========== DFA trie（纯数据结构，子节点用链表，词量小足够）==========

typedef struct trie_node {
  char key[5];              // 本节点对应码点的 UTF-8 字节（根节点为空）
  struct trie_node *child;  // 首子
  struct trie_node *next;   // 兄弟
  bool end;                 // 是否为某敏感词终点
} trie_node_t;

static trie_node_t *g_trie = NULL;
static pthread_mutex_t g_trie_lock = PTHREAD_MUTEX_INITIALIZER;

// 在 node 子节点中找 key（cp 指向码点首字节，len 为字节数），无则按需新建
static trie_node_t *child_get_or_add(trie_node_t *node, const char *cp, int len, bool add) {
  for (trie_node_t *ch = node->child; ch; ch = ch->next) {
    if ((int)strlen(ch->key) == len && memcmp(ch->key, cp, len) == 0) return ch;
  }
  if (!add) return NULL;
  trie_node_t *nn = calloc(1, sizeof(trie_node_t));
  memcpy(nn->key, cp, len);
  nn->key[len] = '\0';
  nn->next = node->child;
  node->child = nn;
  return nn;
}

static void trie_free(trie_node_t *node) {
  if (!node) return;
  trie_node_t *ch = node->child;
  while (ch) {
    trie_node_t *nx = ch->next;
    trie_free(ch);
    ch = nx;
  }
  free(node);
}

// 构建 trie：空词跳过，按码点插入
static trie_node_t *trie_build(char **words, int count) {
  trie_node_t *root = calloc(1, sizeof(trie_node_t));
  for (int w = 0; w < count; w++) {
    const char *word = words[w];
    if (!word || !word[0]) continue;
    trie_node_t *node = root;
    int byte = 0;
    while (word[byte]) {
      int len = cp_len(word + byte);
      node = child_get_or_add(node, word + byte, len, true);
      byte += len;
    }
    node->end = true;
  }
  return root;
}

// 从 DB 启用词重建内存 DFA（对齐 reload）
static void trie_reload(void) {
  int n = 0;
  char **words = db_sword_enabled_words(&n);
  trie_node_t *built = trie_build(words ? words : NULL, n);
  if (words) {
    for (int i = 0; i < n; i++) free(words[i]);
    free(words);
  }
  pthread_mutex_lock(&g_trie_lock);
  trie_node_t *old = g_trie;
  g_trie = built;
  pthread_mutex_unlock(&g_trie_lock);
  trie_free(old);
}

// 首次访问懒构建（等价 NestJS onModuleInit().reload()）
static void trie_ensure(void) {
  pthread_mutex_lock(&g_trie_lock);
  bool need = g_trie == NULL;
  pthread_mutex_unlock(&g_trie_lock);
  if (need) trie_reload();
}

// ========== 检测纯函数（持锁调用）==========

// 返回命中敏感词数组（去重首现顺序），写入 found（cJSON 数组，调用方负责）。不在首个 end 处 break 以兼顾长词
static void match_all(trie_node_t *root, const char *text, cJSON *found) {
  int n = 0;
  int *offs = split_codepoints(text, &n);
  for (int i = 0; i < n; i++) {
    trie_node_t *node = root;
    int j = i;
    while (j < n) {
      const char *cp = text + offs[j];
      int len = offs[j + 1] - offs[j];
      trie_node_t *ch = child_get_or_add(node, cp, len, false);
      if (!ch) break;
      node = ch;
      j++;
      if (node->end) {
        int blen = offs[j] - offs[i];
        char *word = malloc(blen + 1);
        memcpy(word, text + offs[i], blen);
        word[blen] = '\0';
        // 去重：已存在则跳过
        bool dup = false;
        cJSON *it;
        cJSON_ArrayForEach(it, found) {
          if (cJSON_IsString(it) && strcmp(it->valuestring, word) == 0) { dup = true; break; }
        }
        if (!dup) cJSON_AddItemToArray(found, cJSON_CreateString(word));
        free(word);
      }
    }
  }
  free(offs);
}

// 将命中敏感词替换为 '*'（每码点一个），每起点取最长匹配 [i,lastEnd) 掩码；返回 strdup 结果，调用方 free
static char *replace_all(trie_node_t *root, const char *text) {
  int n = 0;
  int *offs = split_codepoints(text, &n);
  // mask[i]=true 表示第 i 个码点被掩码
  bool *mask = calloc(n > 0 ? n : 1, sizeof(bool));
  for (int i = 0; i < n; i++) {
    trie_node_t *node = root;
    int j = i;
    int last_end = -1;
    while (j < n) {
      const char *cp = text + offs[j];
      int len = offs[j + 1] - offs[j];
      trie_node_t *ch = child_get_or_add(node, cp, len, false);
      if (!ch) break;
      node = ch;
      j++;
      if (node->end) last_end = j;
    }
    for (int k = i; k < last_end; k++) mask[k] = true;
  }
  // 重组：掩码码点输出单个 '*'，其余原样
  size_t total = strlen(text) + 1;
  char *out = malloc(total + n);  // 掩码不会扩大（'*' 1 字节 <= 原码点字节）
  int o = 0;
  for (int i = 0; i < n; i++) {
    if (mask[i]) {
      out[o++] = '*';
    } else {
      int len = offs[i + 1] - offs[i];
      memcpy(out + o, text + offs[i], len);
      o += len;
    }
  }
  out[o] = '\0';
  free(mask);
  free(offs);
  return out;
}

// ========== handler 辅助 ==========

static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

static const char *json_str(cJSON *body, const char *key, const char *def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : def;
}

static long json_num(cJSON *body, const char *key, long def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  if (cJSON_IsNumber(it)) return (long)it->valuedouble;
  if (cJSON_IsString(it) && it->valuestring[0]) return atol(it->valuestring);
  return def;
}

// 解析逗号分隔 id 串为动态数组（无上限，对齐 NestJS ParseArrayPipe）。返回 malloc 数组（调用方 free），写入个数到 out_count
static long *parse_id_list(const char *s, int *out_count) {
  *out_count = 0;
  if (!s) return NULL;
  int cap = 16, n = 0;
  long *out = malloc(sizeof(long) * cap);
  if (!out) return NULL;
  const char *p = s;
  while (*p) {
    char *end;
    long v = strtol(p, &end, 10);
    if (end == p) break;
    if (n == cap) { cap *= 2; long *nb = realloc(out, sizeof(long) * cap); if (!nb) { free(out); return NULL; } out = nb; }
    out[n++] = v;
    p = end;
    while (*p == ',') p++;
  }
  *out_count = n;
  return out;
}

// ========== 各端点 ==========

// GET /system/sensitive-word/list 分页查询
static enum MHD_Result do_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:sensitive-word:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_sword_list_json(q(conn, "word"), q(conn, "status"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// POST /system/sensitive-word/test 文本检测（仅需登录，对齐 NestJS test 无权限串）
static enum MHD_Result do_test(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *text = json_str(body, "text", "");

  trie_ensure();
  cJSON *data = cJSON_CreateObject();
  cJSON *words = cJSON_CreateArray();
  char *replaced = NULL;
  pthread_mutex_lock(&g_trie_lock);
  if (text && text[0]) {
    match_all(g_trie, text, words);
    replaced = replace_all(g_trie, text);
  }
  pthread_mutex_unlock(&g_trie_lock);

  // valid = 无命中；replaced：空文本原样
  cJSON_AddBoolToObject(data, "valid", cJSON_GetArraySize(words) == 0);
  cJSON_AddItemToObject(data, "words", words);
  cJSON_AddStringToObject(data, "replaced", replaced ? replaced : (text ? text : ""));
  free(replaced);
  cJSON_Delete(body);

  char *json = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  enum MHD_Result ret = http_send_ok(conn, lang, json);
  free(json);
  return ret;
}

// GET /system/sensitive-word/:id 单查
static enum MHD_Result do_one(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:sensitive-word:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char *data = db_sword_one_json(id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// POST /system/sensitive-word 新增
static enum MHD_Result do_add(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:sensitive-word:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  // word 最大长度 64（对齐 NestJS DTO @MaxLength(64) / varchar(64)）
  if (strlen(json_str(body, "word", "")) > 64) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  db_result_t r = db_sword_add(json_str(body, "word", ""), json_str(body, "status", "0"), json_str(body, "remark", ""));
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  trie_reload();
  return http_send_ok(conn, lang, NULL);
}

// PUT /system/sensitive-word 编辑
static enum MHD_Result do_update(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:sensitive-word:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long id = json_num(body, "id", 0);
  if (id <= 0) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  // word 最大长度 64（对齐 NestJS DTO @MaxLength(64) / varchar(64)）
  if (strlen(json_str(body, "word", "")) > 64) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  db_result_t r = db_sword_update(id, json_str(body, "word", ""), json_str(body, "status", "0"));
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  trie_reload();
  return http_send_ok(conn, lang, NULL);
}

// DELETE /system/sensitive-word/:ids 删除（逗号分隔）
static enum MHD_Result do_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:sensitive-word:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  int count = 0;
  long *ids = parse_id_list(ids_str, &count);
  if (count <= 0) { free(ids); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  db_result_t r = db_sword_delete(ids, count);
  free(ids);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  trie_reload();
  return http_send_ok(conn, lang, NULL);
}

// ========== 路由分发（主控在 router.c 调用）==========
// 命中本模块路径则跑 auth_guard + 对应 handler，置 *matched=true 并返回响应；
// 未匹配则 *matched=false（router 继续后续分发）。path 已剥离 api_global_prefix。
enum MHD_Result register_sensitive_word_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/system/sensitive-word";
  size_t blen = strlen(base);
  int is_mod = strcmp(p, base) == 0 || strncmp(p, "/system/sensitive-word/", blen + 1) == 0;
  if (!is_mod) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 所有端点均需登录态：先跑 JWT 守卫（test 也需登录，仅免权限串）
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen;  // "" | "/list" | "/test" | "/123"

  if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return do_list(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/test") == 0) return do_test(conn, ctx);
  if (strcmp(m, "POST") == 0 && rest[0] == '\0') return do_add(conn, ctx);
  if (strcmp(m, "PUT") == 0 && rest[0] == '\0') return do_update(conn, ctx);

  // 参数化路径 /system/sensitive-word/{id}（rest 形如 "/123" 或 "/1,2,3"）
  if (rest[0] == '/' && rest[1] != '\0' && !strchr(rest + 1, '/')) {
    const char *id_str = rest + 1;
    if (strcmp(m, "GET") == 0) return do_one(conn, ctx, atol(id_str));
    if (strcmp(m, "DELETE") == 0) return do_delete(conn, ctx, id_str);
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}
