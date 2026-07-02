package com.qadmin.modules.system.i18n;

import java.util.LinkedHashMap;
import java.util.Map;

import com.qadmin.common.ApiException;

// 统一业务错误码注册表（对齐 NestJS common/i18n/error_code.ts）
// key（注册表的 Map key）= 对外语义错误码（写入信封 errCode 字段，语言无关，客户端可 key off 它）
// def.key = i18n catalog key（按当前请求语言渲染 msg，见 I18nMessages）
// def.status = 传给 ApiException 的状态码：500=默认(HTTP 200 / body code 500)；401=会话失效(body code 401，前端触发重新登录)；其余按 HTTP 语义
//
// [人工决策-2026-06-14 18:09:40] i18n 错误码路线对齐 NestJS：信封 errCode=语义码，bizErrors 注册表映射语义码→catalog key+status
public final class BizErrors {

  private BizErrors() {}

  // 错误码定义：catalog key + 状态码
  private record Def(String key, int status) {}

  // 注册新错误码：加一行，并在 I18nMessages 各语言包补齐 def.key
  private static final Map<String, Def> REGISTRY = new LinkedHashMap<>();

  static {
    // 登录流程（默认状态码：HTTP 200 / body code 500）
    REGISTRY.put("CAPTCHA_ERROR", new Def("captcha.error", 500));
    REGISTRY.put("USER_PASSWORD_ERROR", new Def("user.password_error", 500));
    REGISTRY.put("TENANT_MISSING", new Def("tenant.missing", 500));
    // 会话/令牌校验失败（body code 401，前端触发重新登录）
    REGISTRY.put("SESSION_EXPIRED", new Def("common.unauthorized", 401));
    REGISTRY.put("USER_INFO_CHANGED", new Def("user.info_changed", 401));
    REGISTRY.put("USER_NOT_EXIST", new Def("user.not_exist_or_deleted", 401));
    REGISTRY.put("USER_DISABLED", new Def("user.disabled", 401));
    REGISTRY.put("TENANT_CHANGED", new Def("tenant.changed", 401));
    // 通用
    REGISTRY.put("FORBIDDEN", new Def("common.forbidden", 403));
    REGISTRY.put("NOT_FOUND", new Def("common.not_found", 500));
    REGISTRY.put("VALIDATION_FAILED", new Def("common.validation_failed", 400));
    // 租户校验失败（HTTP 403 + body code 403，对齐 NestJS error_code.ts；disabled/expired 文案带 {name} 占位）
    REGISTRY.put("TENANT_NOT_EXIST", new Def("tenant.not_exist", 403));
    REGISTRY.put("TENANT_DISABLED", new Def("tenant.disabled", 403));
    REGISTRY.put("TENANT_EXPIRED", new Def("tenant.expired", 403));
  }

  // 抛业务异常：errCode = 对外语义码，msg 按当前请求语言渲染（对齐 bizError）
  public static ApiException bizError(String code) {
    return bizError(code, null);
  }

  // 抛业务异常 + {name} 占位参数
  public static ApiException bizError(String code, Map<String, Object> args) {
    Def def = REGISTRY.get(code);
    if (def == null) throw new IllegalArgumentException("未注册的业务错误码: " + code);
    String msg = I18nMessages.t(def.key(), args);
    return new ApiException(msg, def.status(), code);
  }
}
