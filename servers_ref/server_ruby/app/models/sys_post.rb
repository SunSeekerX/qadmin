# sys_post：岗位。无 association，关联表 sys_user_post 由程序 join/拼接
class SysPost < ApplicationRecord
  self.table_name = 'sys_post'
  self.primary_key = 'post_id'
end
