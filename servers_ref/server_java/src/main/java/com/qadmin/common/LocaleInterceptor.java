package com.qadmin.common;

import java.util.List;

import com.qadmin.config.AppProperties;
import com.qadmin.modules.system.i18n.I18nMessages;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.servlet.http.HttpServletResponse;
import org.springframework.stereotype.Component;
import org.springframework.web.servlet.HandlerInterceptor;

// 请求级 locale 解析（i18n 契约 4.5）：preHandle 协商语言写 LocaleContext，afterCompletion 清理
// 解析顺序：I18N_FORCE_LANG（强制，优先级最高）> x-lang 头 / ?lang > Accept-Language 首标签 > 默认；匹配 精确→前缀→默认
// I18N_ENABLED=false → 直接用默认语言（不看请求头，大陆专用部署）
// 放在鉴权前，保证鉴权/权限异常也能按当前 locale 渲染
@Component
public class LocaleInterceptor implements HandlerInterceptor {

  private final AppProperties props;

  public LocaleInterceptor(AppProperties props) {
    this.props = props;
  }

  @Override
  public boolean preHandle(HttpServletRequest req, HttpServletResponse resp, Object handler) {
    String defaultLang = props.getI18nDefaultLang();
    // 强制语言：优先级最高，即使 enabled 也锁定该语言
    String forceLang = props.getI18nForceLang();
    if (forceLang != null && !forceLang.isBlank()) {
      LocaleContext.set(match(forceLang.trim(), defaultLang));
      return true;
    }
    // 关闭协商：永远用默认语言
    if (!props.isI18nEnabled()) {
      LocaleContext.set(defaultLang);
      return true;
    }

    // 1) 显式 x-lang 头 / ?lang= 优先
    String explicit = req.getHeader("x-lang");
    if (explicit == null || explicit.isBlank()) explicit = req.getParameter("lang");
    if (explicit != null && !explicit.isBlank()) {
      LocaleContext.set(match(explicit.trim(), defaultLang));
      return true;
    }

    // 2) Accept-Language 首标签
    String accept = req.getHeader("Accept-Language");
    if (accept != null && !accept.isBlank()) {
      String first = accept.split(",")[0].trim();
      if (!first.isEmpty()) {
        LocaleContext.set(match(first, defaultLang));
        return true;
      }
    }

    // 3) 默认
    LocaleContext.set(defaultLang);
    return true;
  }

  @Override
  public void afterCompletion(HttpServletRequest req, HttpServletResponse resp, Object handler, Exception ex) {
    LocaleContext.clear();
  }

  // 匹配：精确命中 supported → 语言前缀宽松匹配（zh-CN→zh→zh-*）→ 默认
  private String match(String tag, String defaultLang) {
    List<String> supported = I18nMessages.supportedLangs();
    if (supported.contains(tag)) return tag;
    String prefix = tag.split("-")[0];
    for (String lang : supported) {
      if (lang.startsWith(prefix)) return lang;
    }
    return defaultLang;
  }
}
