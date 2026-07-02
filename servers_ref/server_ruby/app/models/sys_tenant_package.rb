# sys_tenant_package：租户套餐。menu_ids 为 JSON 数组（AR 自动反序列化为 Array）
class SysTenantPackage < ApplicationRecord
  self.table_name = 'sys_tenant_package'
  self.primary_key = 'package_id'
end
