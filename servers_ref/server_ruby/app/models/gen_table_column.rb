# gen_table_column：代码生成字段表。程序关联 table_id，无 ORM 关系
class GenTableColumn < ApplicationRecord
  self.table_name = 'gen_table_column'
  self.primary_key = 'column_id'
end
