# sys_ui_pref：后台用户界面偏好（分页挡位记忆等），一行一个用户（user_id 唯一）
class SysUiPref < ApplicationRecord
  self.table_name = 'sys_ui_pref'
  self.primary_key = 'id'
end
