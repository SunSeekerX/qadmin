package com.qadmin.biz.proxy;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.qadmin.common.TenantContext;
import com.qadmin.common.AuthHolder;
import com.qadmin.config.AppProperties;
import org.springframework.stereotype.Component;

// 代理域的显式租户边界：TLS 读取另允许系统内置模板，其他表由租户插件隔离。
@Component
public class ProxyTenant {
  private final AppProperties props;

  public ProxyTenant(AppProperties props) { this.props = props; }

  public int id() {
    if (!props.isTenantEnable()) return 0;
    Integer id = TenantContext.get();
    if (id == null) throw new IllegalStateException("代理操作缺少租户上下文");
    return id;
  }

  public int effectiveTenant(int ownerId) { return props.isTenantEnable() ? ownerId : 0; }

  public <T> QueryWrapper<T> tlsQuery(boolean sharedBuiltin) {
    QueryWrapper<T> query = new QueryWrapper<>();
    if (!props.isTenantEnable() || ignoreFilter()) return query;
    int tenantId = id();
    if (sharedBuiltin) query.and(q -> q.eq("tenant_id", tenantId).or(b -> b.eq("tenant_id", 0).eq("is_builtin", 1)));
    else query.eq("tenant_id", tenantId);
    return query;
  }

  public String statsPredicate() {
    return !props.isTenantEnable() || ignoreFilter() ? "1 = 1" : "tenant_id = " + id();
  }

  private boolean ignoreFilter() { return TenantContext.isIgnore() && AuthHolder.get() == null; }
}
