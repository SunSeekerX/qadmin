# infra_file：文件记录（表名就是 file，不是 file_record）。程序关联 config_id
class InfraFile < ApplicationRecord
  self.table_name = 'file'
  self.primary_key = 'id'
  self.inheritance_column = :_type_disabled # type 列是业务字段（文件 MIME 类型），禁用 STI
end
