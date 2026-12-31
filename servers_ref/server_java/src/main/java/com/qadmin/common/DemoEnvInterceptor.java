package com.qadmin.common;

import com.qadmin.config.AppProperties;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.servlet.http.HttpServletResponse;
import org.springframework.stereotype.Component;
import org.springframework.web.servlet.HandlerInterceptor;

// 演示环境写拦截（对齐 NestJS guards.ts DemoEnvironmentGuard）
// demoEnv=true 时，非 GET 且非 login/logout/heartbeat 的请求一律拒绝；放在鉴权前更早拒绝
@Component
public class DemoEnvInterceptor implements HandlerInterceptor {

  private final AppProperties props;

  public DemoEnvInterceptor(AppProperties props) {
    this.props = props;
  }

  @Override
  public boolean preHandle(HttpServletRequest req, HttpServletResponse resp, Object handler) {
    if (!props.isDemoEnv()) return true;
    if ("GET".equalsIgnoreCase(req.getMethod())) return true;
    // 登录/登出放行（带全局前缀比对，对齐 NestJS allowUrlArr）
    String prefix = props.getApiPrefix();
    String uri = req.getRequestURI();
    if ("POST".equalsIgnoreCase(req.getMethod()) && uri.equals(prefix + "/session/heartbeat")) return true;
    if (uri.equals(prefix + "/login") || uri.equals(prefix + "/logout")) return true;
    throw new ApiException("演示环境，不允许操作");
  }
}
