# 代理域的行级租户边界；写入同样受作用域约束，后台全库任务须显式 run_ignore。
class BizProxyRecord < ApplicationRecord
  self.abstract_class = true

  default_scope -> {
    if TenantContext.enabled? && !TenantContext.ignore?
      where(tenant_id: current_tenant_id)
    else
      all
    end
  }, all_queries: true

  before_create { self.tenant_id = self.class.current_tenant_id }

  def self.current_tenant_id
    TenantContext.enabled? ? TenantContext.required_tenant_id : 0
  end
end
