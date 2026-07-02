class SysTenant < ApplicationRecord
  self.table_name = 'sys_tenant'
  self.primary_key = 'tenant_id'
end
