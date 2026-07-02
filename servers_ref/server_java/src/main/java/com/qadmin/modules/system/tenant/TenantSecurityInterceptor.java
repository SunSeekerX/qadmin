package com.qadmin.modules.system.tenant;

import com.qadmin.common.AuthHolder;
import com.qadmin.common.LoginUser;
import com.qadmin.common.TenantContext;
import com.qadmin.config.AppProperties;
import com.qadmin.modules.system.i18n.BizErrors;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.servlet.http.HttpServletResponse;
import org.springframework.stereotype.Component;
import org.springframework.web.servlet.HandlerInterceptor;

// 租户安全拦截器（鉴权之后执行，对齐 NestJS TenantSecurityGuard）
// AuthInterceptor 已据 JWT 设好权威隔离上下文（普通租户 set(jwtTid)；平台超管 set(0)+ignore）
// 本拦截器在其后做：header↔JWT 一致性校验、租户合法性校验、平台超管按 header 切到目标租户
@Component
public class TenantSecurityInterceptor implements HandlerInterceptor {

  private final TenantService tenantService;
  private final AppProperties props;

  public TenantSecurityInterceptor(TenantService tenantService, AppProperties props) {
    this.tenantService = tenantService;
    this.props = props;
  }

  @Override
  public boolean preHandle(HttpServletRequest req, HttpServletResponse resp, Object handler) {
    // 多租户关闭：整站单租户，跳过所有校验
    if (!props.isTenantEnable()) return true;

    // 公开端点 / 未登录：AuthHolder 为空，鉴权由 AuthInterceptor 负责，这里不介入
    LoginUser user = AuthHolder.get();
    if (user == null) return true;

    Integer jwtTenantId = user.getTenantId() == null ? 0 : user.getTenantId();
    Integer headerTenantId = TenantContext.getHeaderTenantId();

    // 平台超管（系统租户0）：可跨租户
    // - header 缺失/为0：保持系统租户全局视图（AuthInterceptor 已 set(0)+ignore）
    // - header 指定其他租户：校验目标租户合法后切到该租户上下文，落到目标租户数据范围
    if (jwtTenantId == 0) {
      if (headerTenantId != null && headerTenantId != 0) {
        tenantService.validTenant(headerTenantId);
        TenantContext.set(headerTenantId);
        TenantContext.setIgnore(false);
      }
      return true;
    }

    // 普通租户用户：
    // - header 缺失：AuthInterceptor 已用 JWT 回填上下文
    // - header 与 JWT 不一致：越权
    if (headerTenantId != null && !headerTenantId.equals(jwtTenantId)) {
      throw BizErrors.bizError("TENANT_CHANGED");
    }
    // 校验本租户合法（存在/未停用/未过期）
    tenantService.validTenant(jwtTenantId);
    return true;
  }
}
