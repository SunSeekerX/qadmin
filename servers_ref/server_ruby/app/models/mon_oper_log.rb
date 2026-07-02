# mon_oper_log：操作日志
class MonOperLog < ApplicationRecord
  self.table_name = 'mon_oper_log'
  self.primary_key = 'oper_id'
end
