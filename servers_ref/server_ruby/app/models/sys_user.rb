# sys_user：登录/鉴权查询。无 association，关联表 sys_user_role 等由程序 join/拼接
class SysUser < ApplicationRecord
  self.table_name = 'sys_user'
  self.primary_key = 'user_id'
end
