# sys_config：系统参数。无 association，无前缀表，无 ORM 关系
class SysConfig < ApplicationRecord
  self.table_name = 'sys_config'
  self.primary_key = 'config_id'
end
