# infra_file_config：文件存储配置（表名 file_config，master='1' 唯一主配置，全局共享）
class InfraFileConfig < ApplicationRecord
  self.table_name = 'file_config'
  self.primary_key = 'id'
end
