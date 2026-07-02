# sys_table_size_snapshot：表大小快照（资源监控 6h cron 采集）
class SysTableSizeSnapshot < ApplicationRecord
  self.table_name = 'sys_table_size_snapshot'
  self.primary_key = 'id'
end
