// 验证码端点：captchaImage / check-captcha-required
// 仅当该 IP 失败达阈值才下发；骨架版生成简单数学题 + 极简 SVG（完整美化 SVG 见 knownGaps）
#include "handlers.h"
#include "common/redis.h"
#include "common/redis_keys.h"

#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// 生成 uuid（32 hex，无横线，对齐 captcha key 用法）。强随机优先 /dev/urandom
static void gen_uuid(char *out, int size) {
  static const char *hex = "0123456789abcdef";
  int n = size - 1 < 32 ? size - 1 : 32;
  FILE *f = fopen("/dev/urandom", "rb");
  if (f) {
    for (int i = 0; i < n; i++) { int c = fgetc(f); out[i] = hex[(c < 0 ? 0 : c) & 0xF]; }
    fclose(f);
  } else {
    static int seeded = 0;
    if (!seeded) { srand((unsigned)(time(NULL) ^ (long)(size_t)&seeded)); seeded = 1; }
    for (int i = 0; i < n; i++) out[i] = hex[rand() & 0xF];
  }
  out[n] = '\0';
}

// 极简数学验证码 SVG（a + b）。answer 写入 ans_out。用强随机避免同秒同题
static char *make_math_svg(char *ans_out, int ans_size) {
  unsigned char rb[2] = { 0, 0 };
  FILE *f = fopen("/dev/urandom", "rb");
  if (f) { if (fread(rb, 1, 2, f) != 2) { rb[0] = (unsigned char)time(NULL); } fclose(f); }
  else rb[0] = (unsigned char)time(NULL);
  int a = rb[0] % 9 + 1;
  int b = rb[1] % 9 + 1;
  snprintf(ans_out, ans_size, "%d", a + b);
  char *svg = malloc(512);
  snprintf(svg, 512,
    "<svg xmlns='http://www.w3.org/2000/svg' width='115' height='38'>"
    "<rect width='100%%' height='100%%' fill='#f0f0f0'/>"
    "<text x='10' y='26' font-size='22' fill='#333'>%d + %d = ?</text></svg>",
    a, b);
  return svg;
}

enum MHD_Result handle_captcha_image(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  // scene=register 时强制下发验证码（无视失败次数，防注册滥用，对齐 NestJS createImageCaptcha(force)）
  const char *scene = MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, "scene");
  int force = scene && strcmp(scene, "register") == 0;
  // 登录场景：仅当该 IP 失败达阈值才下发
  if (!force && auth_login_attempts(ctx->client_ip) < 3) {
    // 返回 { captchaEnabled:false } 包进 data（对齐 NestJS createImageCaptcha 返回值经拦截器包 data）
    cJSON *data = cJSON_CreateObject();
    cJSON_AddBoolToObject(data, "captchaEnabled", 0);
    char *djson = cJSON_PrintUnformatted(data);
    enum MHD_Result ret = http_send_ok(conn, lang, djson);
    free(djson);
    cJSON_Delete(data);
    return ret;
  }

  char answer[8];
  char *svg = make_math_svg(answer, sizeof(answer));
  char uuid[40];
  gen_uuid(uuid, sizeof(uuid));

  char keybuf[128];
  redis_set_ex(rk_captcha(keybuf, sizeof(keybuf), uuid), answer, RK_TTL_CAPTCHA);

  // 返回 { captchaEnabled, img, uuid } 包进 data
  cJSON *data = cJSON_CreateObject();
  cJSON_AddBoolToObject(data, "captchaEnabled", 1);
  cJSON_AddStringToObject(data, "img", svg);
  cJSON_AddStringToObject(data, "uuid", uuid);
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  free(svg);
  return ret;
}

enum MHD_Result handle_check_captcha_required(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  // 返回 { captchaRequired } 包进 data（对齐 NestJS checkCaptchaRequired 返回值经拦截器包 data）
  cJSON *data = cJSON_CreateObject();
  cJSON_AddBoolToObject(data, "captchaRequired", auth_login_attempts(ctx->client_ip) >= 3);
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}
