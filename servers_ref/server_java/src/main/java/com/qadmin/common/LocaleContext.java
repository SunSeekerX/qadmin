package com.qadmin.common;

import com.qadmin.modules.system.i18n.I18nMessages;

// 请求级当前语言上下文（ThreadLocal），由 LocaleInterceptor 在 preHandle 写入、afterCompletion 清理
// 对齐 NestJS i18n.ts 的 AsyncLocalStorage：响应序列化最后一刻按当前 locale 把 i18n key 翻成人话
public final class LocaleContext {

  private static final ThreadLocal<String> HOLDER = new ThreadLocal<>();

  private LocaleContext() {}

  // 当前请求语言；未设置回退默认语言（I18nMessages.DEFAULT_LANG）
  public static String get() {
    String lang = HOLDER.get();
    return lang == null ? I18nMessages.DEFAULT_LANG : lang;
  }

  public static void set(String lang) { HOLDER.set(lang); }

  public static void clear() { HOLDER.remove(); }
}
