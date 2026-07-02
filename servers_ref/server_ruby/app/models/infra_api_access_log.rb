# api_access_log：API 访问日志（日志表，无 BaseEntity 列，无 update_time）
class InfraApiAccessLog < ApplicationRecord
  self.table_name = 'api_access_log'
  self.primary_key = 'id'
end
