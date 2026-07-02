# sys_job：定时任务（监控表用 sys_ 前缀对齐同源）
class MonJob < ApplicationRecord
  self.table_name = 'sys_job'
  self.primary_key = 'job_id'
end
