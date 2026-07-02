# mon_job_log：任务调度日志
class MonJobLog < ApplicationRecord
  self.table_name = 'mon_job_log'
  self.primary_key = 'job_log_id'
end
