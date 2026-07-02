package com.qadmin.modules.system.tenant;

import com.qadmin.common.TenantContext;
import com.qadmin.config.AppProperties;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.servlet.http.HttpServletResponse;
import org.springframework.stereotype.Component;
import org.springframework.web.servlet.HandlerInterceptor;

// 租户解析拦截器（前置于鉴权，对齐 NestJS 租户 middleware）
// 职责：把"请求声明的租户号"写入 TenantContext.headerTenantId，供鉴权后 TenantSecurityInterceptor 与 JWT 一致性校验
// 解析优先级：tenant-id 头 > 访问域名（按 sys_tenant.website 查启用租户）
// 不直接 set 隔离上下文（隔离权威由鉴权用 JWT 决定），仅记录声明值；公开端点（登录按域名定位）也能据此兜底
@Component
public class TenantInterceptor implements HandlerInterceptor {

  private final TenantService tenantService;
  private final AppProperties props;

  public TenantInterceptor(TenantService tenantService, AppProperties props) {
    this.tenantService = tenantService;
    this.props = props;
  }

  @Override
  public boolean preHandle(HttpServletRequest req, HttpServletResponse resp, Object handler) {
    // 多租户总开关关闭：整站单租户，不解析
    if (!props.isTenantEnable()) return true;

    // 1) tenant-id 头优先
    String headerVal = req.getHeader("tenant-id");
    if (headerVal != null && !headerVal.isBlank()) {
      try {
        TenantContext.setHeaderTenantId(Integer.valueOf(headerVal.trim()));
        return true;
      } catch (NumberFormatException e) {
        // 非法头忽略，继续尝试域名
      }
    }

    // 2) 按访问域名定位（host 去端口）→ 查启用租户编号
    String host = req.getServerName();
    if (host != null && !host.isBlank()) {
      Integer tid = tenantService.getTenantIdByWebsite(host);
      if (tid != null) TenantContext.setHeaderTenantId(tid);
    }
    return true;
  }

  // 最外层拦截器：afterCompletion 逆序最后执行，兜底清理租户上下文防线程池串号
  @Override
  public void afterCompletion(HttpServletRequest req, HttpServletResponse resp, Object handler, Exception ex) {
    TenantContext.clear();
  }
}
