// 统一响应信封（对齐 NestJS AjaxResult / filter.ts）
//   成功: { code:200, msg, data?... }
//   失败: { code, msg, errCode? }
//   code ∈ {200,400,401,403,500}；HTTP：401/500→HTTP200，403/400→HTTP=code
// 以及 HTTP 请求上下文（method/path/headers/body）

#ifndef QADMIN_HTTP_H
#define QADMIN_HTTP_H

#include <microhttpd.h>

// 请求上下文：从 MHD 抽取的输入 + 累积的 POST body
typedef struct {
  const char *method;
  const char *path;            // 已剥离 api_global_prefix 的路径，如 "/login"
  const char *authorization;   // Authorization 头（可空）
  const char *accept_language; // Accept-Language 头（可空）
  const char *tenant_id_hdr;   // tenant-id 头（可空）
  const char *user_agent;      // User-Agent 头（可空）
  const char *client_ip;       // 远端 IP
  char *body;                  // 累积的请求体（malloc，可空）
  size_t body_len;
  // JWT 守卫注入（鉴权端点用）
  long auth_user_id;
  long auth_tenant_id;
  long idle_expire_at, max_expire_at, next_session_touch; // Unix 秒，SSE 复用同一上下文
} http_ctx_t;

// 发送 JSON 字符串响应。json 串由调用方持有（本函数 copy 进 MHD）
// http_status 为真实 HTTP 状态码
enum MHD_Result http_send_json(struct MHD_Connection *conn, int http_status, const char *json);

// 发送业务成功信封 { code:200, msg:"操作成功", data } —— data_json 为已序列化 data（可空→不带 data）
enum MHD_Result http_send_ok(struct MHD_Connection *conn, const char *lang, const char *data_json);

// 发送「平铺」成功信封：把 fields_json（一个 JSON 对象的内容，不含外层括号）平铺进信封
//   如 token 接口返回 { code:200, msg, token:"..." }
enum MHD_Result http_send_flat(struct MHD_Connection *conn, const char *lang, const char *fields_json_object);

// 按 errCode 发送错误信封（查注册表得 status/catalog，按 lang 渲染 msg）
enum MHD_Result http_send_biz_error(struct MHD_Connection *conn, const char *lang, const char *err_code);

// 发送原始错误信封（无 errCode），code 与 msg 直给
enum MHD_Result http_send_error(struct MHD_Connection *conn, const char *lang, int code, const char *msg);

// 发送原始错误信封，并显式指定真实 HTTP 状态（如 ClickHouse 弱依赖降级需 HTTP 503 + body code 503）
enum MHD_Result http_send_error_status(struct MHD_Connection *conn, int http_status, int code, const char *msg);

// ===== 响应观测（API 访问日志采集用）=====
// http_send_* 系列把本次响应的 HTTP 状态 / 信封 code / msg 记录到线程局部变量
// （MHD thread-per-connection，每请求一线程，线程局部安全）。绕过 http_send_* 的二进制响应
// （zip/文件下载）保持上次 reset 后的默认值（status=200 code=200 msg=""）
// 请求分发前调用 reset，分发后调用 get 读取观测值
void http_obs_reset(void);
void http_obs_get(int *http_status, int *body_code, char *msg, int msg_size);

// 解析逗号分隔的十进制 long ID 列表到 out（最多 max 个），返回解析数量
int http_parse_id_list(const char *s, long *out, int max);

#endif
