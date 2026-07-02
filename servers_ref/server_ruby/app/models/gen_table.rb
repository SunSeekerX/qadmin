# gen_table：代码生成业务表。无 association，无 ORM 关系，列关联由程序拼
class GenTable < ApplicationRecord
  self.table_name = 'gen_table'
  self.primary_key = 'table_id'
end
