# api_error_log：API 错误日志（日志表，记未捕获/服务端异常堆栈）
class InfraApiErrorLog < ApplicationRecord
  self.table_name = 'api_error_log'
  self.primary_key = 'id'
end
